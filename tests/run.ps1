# Run beam.com and the example programs on Windows, and check what they
# print. Run it from the top of the repository to also test
# "beam.com INPUT -o OUTPUT".
# Usage: tests/run.ps1 DIR
# PowerShell 7.3 or later: an empty argument (ssh-keygen -N "") goes to a
# native program only from 7.3.
#Requires -Version 7.3
param([string]$Dir = ".")
# An absolute path: some checks run in another directory.
$Dir = (Resolve-Path $Dir).Path
# The time limit of each check, in seconds (a slow build sets more).
$script:Limit = 120
# The time before CheckOnce starts to read the output (a slow reader).
$script:ReadAfterMs = 0
$fail = 0
$failures = [System.Collections.Generic.List[string]]::new()

# The output of a check: the lines of the standard output and of the
# standard error, in the order that the reader threads of .NET get them.
# The events of Register-ObjectEvent -Action run only between the
# statements of this script, so a part of a long output can stay in the
# queue of events after the end of the program. This class runs on the
# reader threads, and it knows the end of each stream (Data is null).
Add-Type -TypeDefinition @"
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Threading;
public class BeamComOutput {
    public ConcurrentQueue<string> Lines = new ConcurrentQueue<string>();
    CountdownEvent ends = new CountdownEvent(2);
    void Add(object sender, DataReceivedEventArgs e) {
        if (e.Data == null) ends.Signal(); else Lines.Enqueue(e.Data);
    }
    public void Attach(Process p) { p.OutputDataReceived += Add; p.ErrorDataReceived += Add; }
    public bool WaitEnd(int ms) { return ends.Wait(ms); }
}
"@

# Fail TEXT: a failed check, with TEXT in the list "Failed checks".
function Fail($Text) {
    Write-Host "FAIL: $Text"
    $script:fail = 1
    $script:failures.Add($Text)
}

# Skip TEXT: a check that cannot run here. In CI (GITHUB_ACTIONS), each
# check must run, so a skip is a failed check. Skip gives no value, so
# "if ((Test-Path X) -or (Skip ...))" runs the block only when X exists.
function Skip($Text) {
    if ($env:GITHUB_ACTIONS) { Fail "$Text (a skip is a failure in CI)" } else { Write-Host "SKIP: $Text" }
}

# The processes that a check started (Watch, Left): a map of process
# IDs to their start times. Windows gives the ID of a process that ended
# to a new process. Thus a process with a known ID and another start
# time is not the known process, and Left does not give it.
function Same($A, $B) { [math]::Abs(($A - $B).TotalSeconds) -lt 1 }

# Watch ROOT TIME KNOWN: add to KNOWN the process ROOT (started at TIME),
# and each live process that ROOT or a process of KNOWN started. A
# process that ended takes its children out of the tree of Windows, so
# a check calls Watch while it waits, and once more at its end.
function Watch([int]$Root, [datetime]$Time, $Known) {
    if (-not $Known.ContainsKey($Root)) { $Known[$Root] = $Time }
    $live = @{}
    Get-CimInstance Win32_Process -ErrorAction SilentlyContinue |
        ForEach-Object { $live[[int]$_.ProcessId] = $_ }
    do {
        $more = $false
        foreach ($c in @($live.Values)) {
            $id = [int]$c.ProcessId
            $parent = [int]$c.ParentProcessId
            if ($Known.ContainsKey($id) -or -not $Known.ContainsKey($parent)) { continue }
            # A child starts after its parent.
            if ($c.CreationDate -lt $Known[$parent].AddSeconds(-1)) { continue }
            # The parent ID is now the ID of another process, and that
            # process started this one.
            $other = $live[$parent]
            if ($other -and -not (Same $other.CreationDate $Known[$parent]) -and
                $c.CreationDate -ge $other.CreationDate) { continue }
            $Known[$id] = $c.CreationDate
            $more = $true
        }
    } while ($more)
}

# Left KNOWN: the live processes of KNOWN.
function Left($Known) {
    @(Get-CimInstance Win32_Process -ErrorAction SilentlyContinue | Where-Object {
        $Known.ContainsKey([int]$_.ProcessId) -and (Same $_.CreationDate $Known[[int]$_.ProcessId])
    })
}

# StopLeft KNOWN NAME: stop the live processes of KNOWN, and show them.
function StopLeft($Known, $Name) {
    $left = Left $Known
    if ($left.Count -gt 0) {
        Write-Host "Processes of $Name that still run:"
        $left | Format-Table ProcessId, ParentProcessId, Name, CreationDate -AutoSize | Out-String | Write-Host
        $left | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    }
}

# RemoveWork DIR: remove the work directory DIR of a check. A process
# can keep a file open for a short time, so a failure gets more tries
# for 10 s. Then it is a failed check.
function RemoveWork($Path) {
    $err = $null
    for ($try = 1; $try -le 10; $try++) {
        if (-not (Test-Path $Path)) { return }
        try {
            Remove-Item -Recurse -Force $Path -ErrorAction Stop
            return
        } catch {
            $err = $_
            Start-Sleep -Seconds 1
        }
    }
    Fail "cannot remove ${Path}: $err"
}

# Check NAME PATTERN ARGUMENTS [EXPECT] [-Net] [-Tries N]: run the
# program NAME of DIR with ARGUMENTS, and check its exit status and its
# output (CheckOnce). With -Net (as net_check of tests/run.sh), the check
# uses the network: a failure gets two more tries (N - 1 with -Tries),
# after 10 s and after 30 s, and the log shows each try.
function Check($Name, $Pattern, [string[]]$Arguments, [int]$Expect = 0, [switch]$Net, [int]$Tries = 3) {
    for ($try = 1; ; $try++) {
        $script:pending = [System.Collections.Generic.List[string]]::new()
        CheckOnce $Name $Pattern $Arguments $Expect
        if ($script:pending.Count -eq 0) { return }
        if ($Net -and $try -lt $Tries) {
            $wait = $try * 20 - 10
            Write-Host "RETRY: $Name uses the network: try $($try + 1) of $Tries in $wait s"
            Start-Sleep -Seconds $wait
            continue
        }
        $script:fail = 1
        $script:pending | ForEach-Object { $script:failures.Add($_) }
        return
    }
}

# CheckOnce: one try of Check. It adds each failure to $script:pending.
function CheckOnce($Name, $Pattern, [string[]]$Arguments, [int]$Expect) {
    Write-Host "==> $Name"
    # Windows runs an APE file as a PE executable. Use an .exe name.
    $exe = Join-Path $Dir ($Name -replace '\.com$', '.exe')
    if ($Name -match '\.com$') { Copy-Item (Join-Path $Dir $Name) $exe -Force }

    # Run with a time limit. Read the output line by line, so that we see
    # the output before a hang too.
    $env:BEAM_COM_VERBOSE = "1"
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = (Resolve-Path $exe).Path
    # The directory of Push-Location and Set-Location (the process keeps
    # its own working directory).
    $psi.WorkingDirectory = (Get-Location).ProviderPath
    # Quote the arguments with spaces or quotes (the rules of
    # CommandLineToArgvW).
    $psi.Arguments = ($Arguments | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + ($_ -replace '"', '\"') + '"' } else { $_ }
    }) -join ' '
    # BEAM.com writes UTF-8.
    $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.RedirectStandardInput = $true
    $psi.UseShellExecute = $false
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    $output = [BeamComOutput]::new()
    $output.Attach($p)
    $since = Get-Date
    [void]$p.Start()
    # stdin: a pipe at EOF, the same on each runner.
    $p.StandardInput.Close()
    # A slow reader: the read starts after $script:ReadAfterMs.
    if ($script:ReadAfterMs -gt 0) { Start-Sleep -Milliseconds $script:ReadAfterMs }
    $p.BeginOutputReadLine()
    $p.BeginErrorReadLine()

    # Wait, and keep the tree of the processes that the check starts (a
    # port program such as sh.exe, git.exe, tailwind or esbuild).
    $started = try { $p.StartTime } catch { $since }
    $known = @{}
    $deadline = $since.AddSeconds($script:Limit)
    $timedOut = $false
    while (-not $p.WaitForExit(2000)) {
        Watch $p.Id $started $known
        if ((Get-Date) -ge $deadline) { $timedOut = $true; break }
    }
    Watch $p.Id $started $known
    if ($timedOut) {
        Write-Host "FAIL: $Name did not stop in $($script:Limit) seconds. Processes:"
        Left $known | Format-Table ProcessId, ParentProcessId, Name, CreationDate -AutoSize |
            Out-String | Write-Host
        try { $p.Kill($true) } catch { }
    }
    Start-Sleep -Seconds 1
    StopLeft $known $Name
    # The end of the output: the program and its processes stopped, so
    # each write end of the pipes is closed.
    if (-not $output.WaitEnd(30000)) {
        Write-Host "NOTE: the output of $Name did not end in 30 s"
    }
    $all = $output.Lines.ToArray()
    $out = ($all -join "`n")
    $rc = if ($timedOut) { 124 } else { $p.ExitCode }
    # A long output is shortened in the log (the log of CI keeps only its
    # end); the checks read the whole output.
    if ($all.Count -gt 200) {
        Write-Host (($all | Select-Object -First 40) -join "`n")
        Write-Host "... ($($all.Count) lines) ..."
        Write-Host (($all | Select-Object -Last 40) -join "`n")
    } else {
        Write-Host $out
    }
    # The end of the output of a failed check, for the summary.
    $tail = (($all | Select-Object -Last 15) | ForEach-Object { "      | $_" }) -join "`n"
    if ($rc -ne $Expect) {
        Write-Host "FAIL: $Name exited with $rc (expected $Expect)"
        $script:pending.Add("$Name $($Arguments -join ' '): exited with $rc (expected $Expect)`n$tail")
    } else {
        # The patterns are separated by "@@". Each one must be found.
        $ok = $true
        foreach ($pat in ($Pattern -split '@@')) {
            if ($out -notmatch $pat) {
                Write-Host "FAIL: $Name did not print `"$pat`""
                $script:pending.Add("$Name $($Arguments -join ' '): did not print `"$pat`"`n$tail")
                $ok = $false
            }
        }
        # Kernel must accept the inetrc that BEAM.com writes on Windows.
        if ($out -match 'inet_config: syntax error') {
            Write-Host "FAIL: ${Name}: kernel did not accept the inetrc"
            $script:pending.Add("${Name}: kernel did not accept the inetrc")
            $ok = $false
        }
        # The wake-up of the poll thread works up to the exit (C59 of
        # docs/UPSTREAM.md).
        if ($out -match 'on wakeup pipe') {
            Write-Host "FAIL: ${Name}: an error of the wake-up of the poll thread"
            $script:pending.Add("${Name}: an error of the wake-up of the poll thread`n$tail")
            $ok = $false
        }
        if ($ok) { Write-Host "PASS: $Name" }
    }
    # A failed check shows the lines that the log does not have yet: the
    # cause can be there, for example a warning of the compiler.
    if ($script:pending.Count -gt 0 -and $all.Count -gt 200) {
        Write-Host "The lines 41 to $($all.Count - 40) of $Name (the last 2000 of them):"
        Write-Host (($all | Select-Object -Skip 40 | Select-Object -SkipLast 40 | Select-Object -Last 2000) -join "`n")
        Write-Host "The end of the lines of $Name."
    }
}

$patterns = @{
    "greeter" = 'said hello 3 times'
    "crypto_check" = ('sha256\(abc\) = ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad' +
        '@@hmac-sha256 = 5031fe3d989c6d1537a013fa6e739da23463fdaec3b70137d828e36ace221bd0' +
        '@@16 random bytes = 16 bytes@@aes-256-gcm round trip = hello' +
        '@@the known answers of the hashes = ok@@the known answers of the ciphers = ok@@the public keys = ok')
    # "verify peer, N OS certificates": the roots of Windows were exported.
    "tls_check" = 'ports: ok \(os:cmd\)@@tls: local handshake ok@@tls: remote [^ ]* ok \([^)]*verify peer, [0-9]+ OS certificates\)'
}
$patterns["calc"] = '(?m)calc: 1 \+ 2 \* \(3 - 1\) - 8 / 4 = 3\r?$@@(?m)calc: asn1 ber 300980044245414d810103\r?$@@(?m)calc: asn1 decoded BEAM 3\r?$'
$apps = @("greeter", "crypto_check", "tls_check")

# The writes to a non-blocking pipe (c_src/cosmo/beam_com_pipe.c), and the
# pipe of the SSH agent (c_src/cosmo/beam_com_agent.c): the build job of CI
# makes pipe_check.com and agent_check.com with cosmocc.
if ((Test-Path (Join-Path $Dir "pipe_check.com")) -or (Skip "pipe_check.com: not in $Dir")) {
    Check "pipe_check.com" '(?m)^pipe_check: ok' @()
}
if ((Test-Path (Join-Path $Dir "agent_check.com")) -or (Skip "agent_check.com: not in $Dir")) {
    Check "agent_check.com" '(?m)^agent_check: ok' @()
}
# The sends on a non-blocking socket (c_src/cosmo/beam_com_sock.c, C60
# of docs/UPSTREAM.md): they never wait, and the count of a partial send
# is exact.
if ((Test-Path (Join-Path $Dir "sock_check.com")) -or (Skip "sock_check.com: not in $Dir")) {
    Check "sock_check.com" '(?m)^sock_check: EAGAIN after [0-9]+ bytes@@(?m)^sock_check: ok' @()
}
# The memory that a NIF library gets from Windows itself
# (C99 of docs/UPSTREAM.md).
if ((Test-Path (Join-Path $Dir "mem_check.com")) -or (Skip "mem_check.com: not in $Dir")) {
    Check "mem_check.com" '(?m)^mem_check: ok' @()
}
# The copies of the programs of the zip in the cache
# (c_src/cosmo/beam_com_zipexec.c): the name with .exe, the copy of 8
# programs at the same time, and a run of the copy.
if ((Test-Path (Join-Path $Dir "zipexec_check.com")) -or (Skip "zipexec_check.com: not in $Dir")) {
    Check "zipexec_check.com" '(?m)^zipexec_check: ok' @()
}

# Windows on ARM64 (docs/PLATFORMS.md): a program starts its aarch64 half,
# which runs as native code. On x86_64, the x86_64 half runs. The build job
# of CI makes win_arm64_check.com (tests/programs/win_arm64/hello.c: the
# libc with the Windows layer for aarch64), and it gives the loader
# ape-arm64.exe.
$arm64 = $env:PROCESSOR_ARCHITECTURE -eq "ARM64"
$half = if ($arm64) { "aarch64" } else { "x86_64" }
$cpu = if ($arm64) { "ARM64" } else { "AMD64" }
$vm = @("tests/programs/win_arm64/vm.erl", "--", "one", "two words")
if ((Test-Path (Join-Path $Dir "win_arm64_check.com")) -or (Skip "win_arm64_check.com: not in $Dir")) {
    Check "win_arm64_check.com" "hello from the $half half on Windows@@all checks passed" @("one", "two words")
}
Check "beam.com" "cpu of the process=$cpu @@all checks passed" $vm
# The registers x18 and tpidr_el0 on Windows on ARM64, for the loader of
# the precompiled NIF libraries of Linux (tests/programs/win_arm64/regs.c).
# The probe writes its answers to the log.
if ($arm64 -and ((Test-Path (Join-Path $Dir "win_arm64_regs.com")) -or (Skip "win_arm64_regs.com: not in $Dir"))) {
    Check "win_arm64_regs.com" '(?m)^regs: done' @()
}
if ($arm64) {
    # BEAM_COM_NATIVE=0: the x86_64 half, under the emulation of Windows.
    $env:BEAM_COM_NATIVE = "0"
    Check "beam.com" 'cpu of the process=AMD64 @@all checks passed' $vm
    Remove-Item Env:BEAM_COM_NATIVE
    # The C checks above ran their x86_64 half. With the loader,
    # their aarch64 half runs.
    if ((Test-Path (Join-Path $Dir "ape-arm64.exe")) -or (Skip "ape-arm64.exe: not in $Dir")) {
        foreach ($c in @("pipe_check", "agent_check", "zipexec_check", "sock_check", "mem_check")) {
            if (Test-Path (Join-Path $Dir "$c.com")) {
                Check "ape-arm64.exe" "(?m)^${c}: ok" @((Join-Path $Dir "$c.com"))
            }
        }
    }
}

# The commands of the default beam.com.
# With no input, beam.com runs the project in the current directory. The
# top of the repository is a Mix project, so this check runs in an empty
# directory.
$empty = Join-Path ([System.IO.Path]::GetTempPath()) "beam_com_empty_$PID"
New-Item -ItemType Directory -Force $empty | Out-Null
Push-Location $empty
Check "beam.com" 'run INPUT \(default: the project in this directory\)@@make an executable of INPUT' @()
Pop-Location
Remove-Item $empty -Force
Check "beam.com" 'run INPUT \(default: the project in this directory\)' @("--help")
Check "beam.com" 'Erlang/OTP  : 29\.@@OS type     : unix/windows@@Emulator    : jit@@stdlib-@@esqlite-@@wasm-' @("--version")
# The output after >> of cmd.exe goes to the end of the file. Before, it
# replaced the start of the file (C115 of docs/UPSTREAM.md).
Push-Location $Dir
cmd /c "echo first>append.txt& beam.com --version>>append.txt& echo last>>append.txt"
$append = (Get-Content append.txt) -join "|"
Remove-Item append.txt
Pop-Location
if ($append -match '^first\|.*Erlang/OTP  : 29\..*\|last$') {
    Write-Host "PASS: beam.com --version >> FILE of cmd.exe"
} else {
    Fail "beam.com --version >> FILE of cmd.exe: $append"
}
Check "beam.com" 'nosuch: not a .erl, .ex or .exs file, or a directory' @("nosuch") 1
Check "beam.com" 'there is no command build' @("build") 1
# The --strace flag of the Cosmopolitan runtime (README, "Debugging").
Check "beam.com" 'SYS @@Erlang/OTP  : ' @("--strace", "--version")

# Releases made with rebar3 and added with zip (by CI).
foreach ($app in $apps) {
    if (Test-Path (Join-Path $Dir "$app.com")) {
        Check "$app.com" $patterns[$app] @() -Net:($app -eq "tls_check")
    }
}

# beam.com INPUT -o OUTPUT, on this system: an example and the check
# programs of the repository.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*hashsum.b.com' @("examples/hashsum.erl", "-o", "$Dir/hashsum.b.com")
    if (Test-Path (Join-Path $Dir "hashsum.b.com")) {
        Check "hashsum.b.com" '(?m)^ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc$' @("abc")
    }
    # calc is only for beam.com INPUT -o OUTPUT (it has .xrl, .yrl and ASN.1 files).
    foreach ($app in ($apps + @("calc"))) {
        $src = if ($app -eq "greeter") { "examples/$app" } else { "tests/programs/$app" }
        Check "beam.com" "wrote .*$app.b.com" @($src, "-o", "$Dir/$app.b.com")
        if (Test-Path (Join-Path $Dir "$app.b.com")) {
            Check "$app.b.com" $patterns[$app] @() -Net:($app -eq "tls_check")
        }
    }
}
# One-file programs (beam_com_script) and the command line of beam.com.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*script_check.b.com' @("tests/programs/script_check.erl", "-o", "$Dir/script_check.b.com")
    if (Test-Path (Join-Path $Dir "script_check.b.com")) {
        Check "script_check.b.com" '(?m)argc 4@@(?m)^arg a$@@(?m)^arg b c$@@(?m)^arg é$@@(?m)^arg 日本$' @("args", "a", "b c", "é", "日本")
        Check "script_check.b.com" '(?m)argc 4@@(?m)^arg \+S$@@(?m)^arg 1$@@(?m)^arg -extra$@@(?m)^arg x$' @("args", "+S", "1", "-extra", "x")
        Check "script_check.b.com" 'returning' @("return")
        Check "script_check.b.com" 'raising@@exception error: \{boom,42\}' @("raise") 127
        Check "script_check.b.com" 'exception throw: thrown_value' @("throw") 127
        Check "script_check.b.com" 'exception exit: normal' @("exit") 127
        Check "script_check.b.com" 'halting 3' @("halt", "3") 3
        Check "script_check.b.com" '(?m)^line 100000$@@(?m)^last line$' @("big")
        # A long output in one write, and the same with a slow reader: the
        # read starts after 3 s. Each line must arrive.
        Check "script_check.b.com" '(?m)^line 1000000$@@(?m)^last line$' @("big", "1000000")
        $script:ReadAfterMs = 3000
        Check "script_check.b.com" '(?m)^line 1000000$@@(?m)^last line$' @("big", "1000000")
        $script:ReadAfterMs = 0
        Check "script_check.b.com" 'returned' @("spawn")
        $env:ERL_FLAGS = "+S 1"
        Check "script_check.b.com" '(?m)^schedulers 1$' @("info")
        Remove-Item Env:ERL_FLAGS
    }
    # init:stop/0, and then a message that init does not know
    # (patches/otp/0012-init-stop-in-boot.patch).
    Check "beam.com" '(?m)^stop_check: ok' @("tests/programs/stop_check.erl")
    # The peer module of OTP: the program starts its own file in erl mode
    # as a port program (posix_spawn(), C16 of docs/UPSTREAM.md), then the
    # exit status of a port program, os:cmd/1 with the sh of Git, findstr
    # (a reader with large reads), a listen socket that a port program
    # must not get, the suffix .exe, a script and nouse_stdio.
    Check "beam.com" 'wrote .*peer_check.b.com' @("tests/programs/peer_check.erl", "-o", "$Dir/peer_check.b.com")
    if (Test-Path (Join-Path $Dir "peer_check.b.com")) {
        $peerLine = 'release [0-9]+, sum 6, own code true, error boom, bytes 1000000, sent 1000000'
        Check "peer_check.b.com" ("(?m)^peer standard_io: $peerLine`$@@(?m)^peer tcp: $peerLine`$@@(?m)^exit status 3`$@@(?m)^cmd hello`$@@(?m)^slow reader 200000`$@@(?m)^halt reader 65537`$" +
            '@@(?m)^native reader true$@@(?m)^powershell ok$@@(?m)^closed listen socket refused$@@(?m)^find executable true$@@(?m)^script ok$@@(?m)^nouse_stdio fd ping$@@(?m)^arguments true$') @()
    }
    # A run: the executable in the cache, with the arguments after "--"
    # and the exit status of the program (no port program: also here).
    Check "beam.com" '(?m)^ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc$' @("examples/hashsum.erl", "--", "abc")
    Check "beam.com" '(?m)^usage: hashsum TEXT' @("examples/hashsum.erl") 2
    # The poll thread of ERTS sees each change of its set at once (C59 of
    # docs/UPSTREAM.md). Before, a round trip over loopback took up to 10 ms.
    Check "beam.com" '(?m)^poll: 500 round trips, [0-9.]* ms each: ok$' @("tests/programs/poll_check.erl")
    # Large sends between two processes of one VM end, also with one
    # scheduler online (C60): a send does not wait for the peer.
    Check "beam.com" '(?m)^send_check: passive, 64 MiB in [0-9]+ ms: ok@@(?m)^send_check: once, 64 MiB in [0-9]+ ms: ok@@(?m)^send_check: late, 16 MiB in [0-9]+ ms: ok@@(?m)^send_check: ok' @("tests/programs/send_check.erl")
    # Many sockets in the set of the poll thread (C61 to C63): 300 sockets
    # get events, the idle VM uses little CPU, and a reset reaches a send.
    Check "beam.com" '(?m)^fds_check: 150 pairs, one message on each: ok@@(?m)^fds_check: idle with 300 sockets, [0-9]+ ms of CPU in 3 s: ok@@(?m)^fds_check: a reset while a send waits: .*: ok@@(?m)^fds_check: ok' @("tests/programs/fds_check.erl")
    # The close of a written file does not wait for the disk (C64), and
    # the close of a socket with a linger ends the connection (C65).
    Check "beam.com" '(?m)^close_check: close of a written file, median [0-9]+ us: ok@@(?m)^close_check: close with a linger, .*: ok@@(?m)^close_check: ok' @("tests/programs/close_check.erl", "--", $Dir)
    # reuseaddr and reuseport as in Erlang/OTP for Windows (C66).
    Check "beam.com" '(?m)^reuse_check: two UDP sockets on one port: ok@@(?m)^reuse_check: a second TCP listener .*: ok@@(?m)^reuse_check: ok' @("tests/programs/reuse_check.erl")
    # The socket NIF (C79, O31): TCP, UDP, the select messages, options,
    # and gen_tcp and gen_udp with {inet_backend, socket}.
    Check "beam.com" '(?m)^socket_check: open and close: ok@@(?m)^socket_check: tcp: connect, send and recv: ok@@(?m)^socket_check: nowait: the select messages of accept and recv: ok@@(?m)^socket_check: udp: sendto and recvfrom: ok@@(?m)^socket_check: udp: empty datagrams: ok@@(?m)^socket_check: msg: sendmsg and recvmsg: ok@@(?m)^socket_check: msg: the control message of recvttl: ok@@(?m)^socket_check: msg: sendmsg with a control message, .*: ok@@(?m)^socket_check: options: each value reads back: ok@@(?m)^socket_check: options: type: ok@@(?m)^socket_check: gen_tcp with inet_backend socket: ok@@(?m)^socket_check: gen_udp with inet_backend socket: ok@@(?m)^socket_check: ok' @("tests/programs/socket_check.erl")
    # A precompiled NIF library from Hex (beam_com_nif_so.c): the builds
    # of rusty_csv 0.5.0 for musl and glibc, for the CPU of the process.
    # On arm64, the stubs of the loader keep x18 (the TEB). The program
    # skips the build for macOS on each Windows.
    foreach ($abi in @("musl", "gnu")) {
        Check "beam.com" '(?m)^so_check: compile and load in [0-9]+ ms: ok@@(?m)^so_check: parse_string_parallel, 200000 rows: ok@@(?m)^so_check: 50 processes at a time: ok@@(?m)^so_check: ok' @("tests/programs/so_check.erl", "--", $abi, (Join-Path $Dir "so-$abi")) -Net
    }
    Check "beam.com" '(?m)^so_check: darwin: .*: skip@@(?m)^so_check: ok' @("tests/programs/so_check.erl", "--", "darwin", (Join-Path $Dir "so-darwin"))
    # A precompiled NIF library of Rust that names much of the std of Rust
    # for glibc: ex_keccak 0.7.8 for the CPU of the process.
    Check "beam.com" '(?m)^keccak_check: Keccak-256 of two inputs: ok@@(?m)^keccak_check: 50 processes at a time: ok@@(?m)^keccak_check: ok' @("tests/programs/keccak_check.erl", "--", (Join-Path $Dir "keccak")) -Net
    # A precompiled NIF of C from Hex: the build of exqlite 0.44.0
    # (SQLite) for glibc and the CPU, with the shims of the C library.
    Check "beam.com" '(?m)^exqlite_check: compile and load in [0-9]+ ms: ok@@(?m)^exqlite_check: two connections of a file and its lock: ok@@(?m)^exqlite_check: the WAL mode: ok@@(?m)^exqlite_check: 50 processes at a time: ok@@(?m)^exqlite_check: ok' @("tests/programs/exqlite_check.erl", "--", "linux", (Join-Path $Dir "exqlite-linux")) -Net
    Check "beam.com" '(?m)^exqlite_check: darwin: .*: skip@@(?m)^exqlite_check: ok' @("tests/programs/exqlite_check.erl", "--", "darwin", (Join-Path $Dir "exqlite-darwin"))
    # A Mix project with eight packages that have a NIF
    # (tests/programs/nif_deps_check), with no custom build: the linked
    # NIFs, picosat_elixir with the C compiler, and the precompiled
    # NIF libraries of Linux of vix, rusty_csv and ex_pdfium.
    $script:Limit = 600
    Check "beam.com" '(?m)^nif_deps_check: esqlite: ok@@(?m)^nif_deps_check: exqlite: ok@@(?m)^nif_deps_check: bcrypt_elixir: ok@@(?m)^nif_deps_check: argon2_elixir: ok@@(?m)^nif_deps_check: picosat_elixir: ok@@(?m)^nif_deps_check: vix: ok@@(?m)^nif_deps_check: rusty_csv: ok@@(?m)^nif_deps_check: ex_pdfium: ok@@(?m)^nif_deps_check: 8 of 8 work' @("tests/programs/nif_deps_check") -Net
    # The program of -o of the same project, made once on Linux for x86_64
    # in the job build (build.yml), with the precompiled NIFs of each
    # platform.
    $script:Limit = 300
    if ((Test-Path (Join-Path $Dir "nif_deps_check.com")) -or (Skip "nif_deps_check.com: not in $Dir")) {
        Check "nif_deps_check.com" '(?m)^nif_deps_check: esqlite: ok@@(?m)^nif_deps_check: exqlite: ok@@(?m)^nif_deps_check: bcrypt_elixir: ok@@(?m)^nif_deps_check: argon2_elixir: ok@@(?m)^nif_deps_check: picosat_elixir: ok@@(?m)^nif_deps_check: vix: ok@@(?m)^nif_deps_check: rusty_csv: ok@@(?m)^nif_deps_check: ex_pdfium: ok@@(?m)^nif_deps_check: 8 of 8 work' @()
    }
    # C code that the compiler in beam.com compiles (docs/NIFS.md, "C code
    # of a project"): c_src/ of the project, and two packages of Hex with
    # port_specs. Then the program of -o of the same project from the job
    # build, with the libraries of both CPUs.
    $csrc = '(?m)^c_src_check: a resource: ok@@(?m)^c_src_check: the C library on [a-z0-9_]+: ok@@(?m)^c_src_check: badarg: ok@@(?m)^c_src_check: the C language: builtin functions: ok@@(?m)^c_src_check: the C language: thread-local data: ok@@(?m)^c_src_check: the functions of C: ok@@(?m)^c_src_check: 50 processes: ok@@(?m)^c_src_check: jiffy: .*: ok@@(?m)^c_src_check: b64fast: ok@@(?m)^c_src_check: ok'
    Check "beam.com" $csrc @("tests/programs/c_src_check", "--main", "c_src_check") -Net
    if ((Test-Path (Join-Path $Dir "c_src_check.com")) -or (Skip "c_src_check.com: not in $Dir")) {
        Check "c_src_check.com" $csrc @()
    }
    # The other compiler, for the edge: this system makes the program, and
    # the WebAssembly in beam.com runs its libraries.
    $edge = Join-Path $Dir "c_edge_check.com"
    Check "beam.com" '(?m)^  edge: [0-9]+ files' @("tests/programs/c_src_check", "--main", "c_src_check", "-o", $edge) -Net
    $env:BEAM_COM_NIF_NATIVE = "0"
    Check "c_edge_check.com" ($csrc + '@@(?m)^c_src_check: the C library on wasm32: ok') @()
    Remove-Item env:BEAM_COM_NIF_NATIVE
    Remove-Item $edge -Force -ErrorAction SilentlyContinue
    # The same for C code with a Makefile: the project uses elixir_make,
    # and its packages use elixir_make, a hook of rebar3 or a compiler of
    # their own. The make, the compiler, sh, mkdir and cp come from
    # beam.com: PATH has only the folders of Windows. Then the program from
    # the job build.
    $make = '(?m)^c_make_check: the Makefile of the project: ok@@(?m)^c_make_check: brotli: ok@@(?m)^c_make_check: lz4: ok@@(?m)^c_make_check: cmark: ok@@(?m)^c_make_check: sha3: ok@@(?m)^c_make_check: picosat_elixir: ok@@(?m)^c_make_check: esqlite: ok@@(?m)^c_make_check: siphash: ok@@(?m)^c_make_check: ok'
    $path = $env:PATH
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $limitSaved = $script:Limit
    $script:Limit = 600
    Check "beam.com" $make @("tests/programs/c_make_check") -Net
    $script:Limit = $limitSaved
    $env:PATH = $path
    Remove-Item "tests/programs/c_make_check/_build", "tests/programs/c_make_check/deps" -Recurse -Force -ErrorAction SilentlyContinue
    if ((Test-Path (Join-Path $Dir "c_make_check.com")) -or (Skip "c_make_check.com: not in $Dir")) {
        Check "c_make_check.com" $make @()
    }
    # C++ code, with the clang of CI, else the download of beam.com
    # (tests/run.sh). clang is a program for x86_64, also on ARM64.
    $cxx = '(?m)^cxx_src_check: C\+\+: constructors: ok@@(?m)^cxx_src_check: C\+\+: exceptions: ok@@(?m)^cxx_src_check: C\+\+: threads: ok@@(?m)^cxx_src_check: C\+\+: first_use: ok@@(?m)^cxx_src_check: C\+\+: streams: ok@@(?m)^cxx_src_check: C\+\+: files: ok@@(?m)^cxx_src_check: C\+\+: language: ok@@(?m)^cxx_src_check: C\+\+: c_library: ok@@(?m)^cxx_src_check: C with complex numbers: ok@@(?m)^cxx_src_check: C with integers of 128 bits: ok@@(?m)^cxx_src_check: snappyer: ok@@(?m)^cxx_src_check: stringprep: ok@@(?m)^cxx_src_check: simdjsone: ok@@(?m)^cxx_src_check: ok'
    $file = Get-ChildItem (Join-Path $Dir "cxx-*-x86_64.tar.zst") | Select-Object -First 1
    if ($file) { $env:BEAM_COM_CXX = $file.FullName }
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    $script:Limit = 900
    Check "beam.com" $cxx @("tests/programs/cxx_src_check") -Net
    # The same with Mix: it compiles the deps with rebar3, and it removes
    # the applications that the project does not need from the code path.
    Check "beam.com" '(?m)^cxx_src_check: simdjsone: ok@@(?m)^cxx_src_check: ok' @("tests/programs/cxx_src_check", "--tool", "mix-release") -Net
    $script:Limit = $limitSaved
    $env:PATH = $path
    Remove-Item env:BEAM_COM_CXX -ErrorAction SilentlyContinue
    Remove-Item "tests/programs/cxx_src_check/_build", "tests/programs/cxx_src_check/deps" -Recurse -Force -ErrorAction SilentlyContinue
    if ((Test-Path (Join-Path $Dir "cxx_src_check.com")) -or (Skip "cxx_src_check.com: not in $Dir")) {
        Check "cxx_src_check.com" $cxx @()
    }
    # A Mix project that Mix itself builds (config/runtime.exs), with
    # tiktoken (which needs the package rustler), ex_ratatui and esqlite.
    # No pattern for the line "Mix gets the deps" (see tests/run.sh).
    $script:Limit = 600
    Check "beam.com" '(?m)^nif_release_check: tiktoken: ok@@(?m)^nif_release_check: esqlite: ok@@(?m)^nif_release_check: ex_ratatui: ok' @("tests/programs/nif_release_check") -Net
    Remove-Item "tests/programs/nif_release_check/_build", "tests/programs/nif_release_check/deps" -Recurse -Force -ErrorAction SilentlyContinue
    # A Mix project with 17 popular packages that have a precompiled NIF
    # (tests/programs/nif_top_check), and the program of -o of it from
    # the job build. The program shows the line of each package, and then
    # the count. wasmex runs with the epoll of the loader
    # (c_src/cosmo/beam_com_nif_epoll.c), and on x64 explorer runs with the
    # stubs for its thread-local data (docs/NIFS.md).
    $top = '(?m)^nif_top_check: explorer: ok@@(?m)^nif_top_check: wasmex: ok@@(?m)^nif_top_check: 17 of 17 work'
    $script:Limit = 1200
    # An HTTPS request of the NIF library of explorer also works: the
    # loader gives it the root certificates of Windows.
    Check "beam.com" ($top + '@@(?m)^nif_top_check: explorer over HTTPS: ok') @("tests/programs/nif_top_check") -Net
    if ((Test-Path (Join-Path $Dir "nif_top_check.com")) -or (Skip "nif_top_check.com: not in $Dir")) {
        Check "nif_top_check.com" $top @()
    }
    $script:Limit = 120
    # A small NIF library of Linux (tests/cosmo/so_probe.c, from build.yml)
    # for the CPU of the process: on arm64, the stubs keep x18 (the TEB).
    $soProbe = if ($arm64) { "so_probe.so" } else { "so_probe_x86_64.so" }
    if ((Test-Path (Join-Path $Dir $soProbe)) -or (Skip "${soProbe}: not in $Dir")) {
        Check "beam.com" '(?m)^so_probe_check: 1000 calls of the program: ok@@(?m)^so_probe_check: 16 threads, 16 key destructors, 1 call of pthread_once: ok@@(?m)^so_probe_check: 4 threads with the locks of an older g\+\+ \(7\): ok@@(?m)^so_probe_check: the mutexes and condition variables of Linux \(127\): ok@@(?m)^so_probe_check: qsort of 10000 integers: ok@@(?m)^so_probe_check: 1000 resources and their destructors: ok@@(?m)^so_probe_check: 1000 calls through enif_schedule_nif: ok@@(?m)^so_probe_check: 8 threads of enif_thread_create: ok@@(?m)^so_probe_check: setjmp and longjmp of the library, 3 forms: ok@@(?m)^so_probe_check: sigaction, raise and pthread_sigmask of Linux: ok@@(?m)^so_probe_check: nftw of 3 files and 2 folders: ok@@(?m)^so_probe_check: the signal mask of sigsetjmp and siglongjmp: ok@@(?m)^so_probe_check: 2 libraries in the folder of the NIF: ok@@(?m)^so_probe_check: dlopen, dlsym, dlerror and dladdr of a library: ok@@(?m)^so_probe_check: raw system calls of Linux \(31\): ok@@(?m)^so_probe_check: raw system calls of Linux for files \(524287\): ok@@(?m)^so_probe_check: epoll and eventfd of Linux \(9\): ok@@(?m)^so_probe_check: raw system calls of epoll and eventfd \(9\): ok@@(?m)^so_probe_check: more of epoll and eventfd \(4095\): ok@@(?m)^so_probe_check: 64 mappings of 4 GB with PROT_NONE \(127\): ok@@(?m)^so_probe_check: a file with memory of the library: ok@@(?m)^so_probe_check: the network functions of Linux \(4095\): ok@@(?m)^so_probe_check: the root certificates of Windows: ok@@(?m)^so_probe_check: the settings of a terminal \(1\): ok@@(?m)^so_probe_check: handlers of SIGSEGV and SIGILL, and new code \(7\): ok@@(?m)^so_probe_check: a library that is not in the folder: an error that names it: ok@@(?m)^so_probe_check: the initial exec model of thread-local data: ok@@(?m)^so_probe_check: the unwinder: 2 personality routines, a cleanup, and [0-9]+ frames: ok@@(?m)^so_probe_check: 50 processes at a time: ok@@(?m)^so_probe_check: ok' @("tests/programs/so_probe_check.erl", "--", $Dir)
    }
    # A NIF library of Linux in C++ with the libstdc++.so.6 of GCC in its
    # folder (tests/cosmo/cxx_probe.cc, from build.yml), for the CPU of the
    # process, and alone, with the libstdc++.so.6 of beam.com.
    $cxxProbe = if ($arm64) { "cxx_probe-aarch64" } else { "cxx_probe-x86_64" }
    if ((Test-Path (Join-Path $Dir $cxxProbe)) -or (Skip "${cxxProbe}: not in $Dir")) {
        Check "beam.com" '(?m)^cxx_check: load with libstdc\+\+\.so\.6 of its folder: ok@@(?m)^cxx_check: 18 parts of libstdc\+\+: ok@@(?m)^cxx_check: 20 processes at a time: ok@@(?m)^cxx_check: ok' @("tests/programs/cxx_check.erl", "--", $Dir)
        Check "beam.com" '(?m)^cxx_check: load with the libstdc\+\+\.so\.6 of beam\.com: ok@@(?m)^cxx_check: 18 parts of libstdc\+\+: ok@@(?m)^cxx_check: 20 processes at a time: ok@@(?m)^cxx_check: ok' @("tests/programs/cxx_check.erl", "--", "bundled", $Dir)
    }
    if ($arm64) {
        # BEAM_COM_NATIVE=0: the x86_64 half, under the emulation of
        # Windows, loads the x86_64 files of Linux (docs/NIFS.md).
        $env:BEAM_COM_NATIVE = "0"
        Check "beam.com" '(?m)^so_check: compile and load in [0-9]+ ms: ok@@(?m)^so_check: 50 processes at a time: ok@@(?m)^so_check: ok' @("tests/programs/so_check.erl", "--", "gnu", (Join-Path $Dir "so-x64-gnu")) -Net
        Check "beam.com" '(?m)^exqlite_check: compile and load in [0-9]+ ms: ok@@(?m)^exqlite_check: the WAL mode: ok@@(?m)^exqlite_check: ok' @("tests/programs/exqlite_check.erl", "--", "linux", (Join-Path $Dir "exqlite-x64")) -Net
        if (Test-Path (Join-Path $Dir "so_probe_x86_64.so")) {
            Check "beam.com" '(?m)^so_probe_check: setjmp and longjmp of the library, 3 forms: ok@@(?m)^so_probe_check: sigaction, raise and pthread_sigmask of Linux: ok@@(?m)^so_probe_check: the signal mask of sigsetjmp and siglongjmp: ok@@(?m)^so_probe_check: 2 libraries in the folder of the NIF: ok@@(?m)^so_probe_check: dlopen, dlsym, dlerror and dladdr of a library: ok@@(?m)^so_probe_check: raw system calls of Linux \(31\): ok@@(?m)^so_probe_check: raw system calls of Linux for files \(524287\): ok@@(?m)^so_probe_check: epoll and eventfd of Linux \(9\): ok@@(?m)^so_probe_check: raw system calls of epoll and eventfd \(9\): ok@@(?m)^so_probe_check: more of epoll and eventfd \(4095\): ok@@(?m)^so_probe_check: 64 mappings of 4 GB with PROT_NONE \(127\): ok@@(?m)^so_probe_check: a file with memory of the library: ok@@(?m)^so_probe_check: the network functions of Linux \(4095\): ok@@(?m)^so_probe_check: the root certificates of Windows: ok@@(?m)^so_probe_check: the settings of a terminal \(1\): ok@@(?m)^so_probe_check: handlers of SIGSEGV and SIGILL, and new code \(7\): ok@@(?m)^so_probe_check: a library that is not in the folder: an error that names it: ok@@(?m)^so_probe_check: the initial exec model of thread-local data: ok@@(?m)^so_probe_check: the unwinder: 2 personality routines, a cleanup, and [0-9]+ frames: ok@@(?m)^so_probe_check: ok' @("tests/programs/so_probe_check.erl", "--", $Dir)
        }
        if (Test-Path (Join-Path $Dir "cxx_probe-x86_64")) {
            Check "beam.com" '(?m)^cxx_check: load with libstdc\+\+\.so\.6 of its folder: ok@@(?m)^cxx_check: 18 parts of libstdc\+\+: ok@@(?m)^cxx_check: 20 processes at a time: ok@@(?m)^cxx_check: ok' @("tests/programs/cxx_check.erl", "--", $Dir)
            Check "beam.com" '(?m)^cxx_check: load with the libstdc\+\+\.so\.6 of beam\.com: ok@@(?m)^cxx_check: 18 parts of libstdc\+\+: ok@@(?m)^cxx_check: 20 processes at a time: ok@@(?m)^cxx_check: ok' @("tests/programs/cxx_check.erl", "--", "bundled", $Dir)
        }
        Remove-Item Env:BEAM_COM_NATIVE
    }
    # 100 timers of 1 ms take less than 800 ms, not 1.5 s (C67).
    Check "beam.com" '(?m)^timer_check: 100 calls of timer:sleep\(1\) in [0-9]+ ms: ok@@(?m)^timer_check: 100 waits of receive after 1 in [0-9]+ ms: ok@@(?m)^timer_check: ok' @("tests/programs/timer_check.erl", "--", "800")
    # The removal of a directory with a file fails at once (C68).
    Check "beam.com" '(?m)^rmdir_check: del_dir of a directory with a file, 10 times, at most [0-9]+ ms: ok@@(?m)^rmdir_check: ok' @("tests/programs/rmdir_check.erl", "--", $Dir)
    Check "beam.com" 'none.erl: no such file' @("none.erl") 1
    Check "beam.com" 'unknown option -z' @("x.erl", "-z") 1
    Check "beam.com" 'option -o needs a value' @("x.erl", "-o") 1
    Check "beam.com" 'the application nosuch is not in beam.com' @("examples/hashsum.erl", "-a", "nosuch", "-o", "$Dir/never.com") 1
}

# The sandbox (--allow-*) on Windows (c_src/cosmo/beam_com_fs.c): the
# check of the paths, no network without net, and a job object of one
# process without run. The host list of --allow-net works on Windows too
# (see below).
if (Test-Path "examples") {
    Check "beam.com" '--allow-net: a bad domain' @("tests/programs/sandbox_check.erl", "--allow-net=*.com", "-o", "$Dir/never.com") 1
    Check "beam.com" 'wrote .*sandbox_net.com' @("tests/programs/sandbox_check.erl", "-N", "--allow-read=/etc", "-o", "$Dir/sandbox_net.com")
    if (Test-Path (Join-Path $Dir "sandbox_net.com")) {
        Remove-Item (Join-Path $Dir "sandbox.tmp") -ErrorAction SilentlyContinue
        Check "sandbox_net.com" 'a job object of one process@@read: error eacces@@write: error eacces@@listen: ok@@done' @("read", "$Dir/beam.com", "write", "$Dir/sandbox.tmp", "listen")
    }
    # A directory of --allow-write, with another case of the name. ".."
    # leaves it, and Windows reads ".. " as "..", so the check refuses it.
    $rw = Join-Path $Dir "sandbox-w"
    Remove-Item $rw -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory $rw | Out-Null
    Check "beam.com" 'wrote .*sandbox_rw.com' @("tests/programs/sandbox_check.erl", "--allow-write=$rw", "-o", "$Dir/sandbox_rw.com")
    if (Test-Path (Join-Path $Dir "sandbox_rw.com")) {
        Check "sandbox_rw.com" 'a job object of one process@@read: error eacces@@write: ok@@write: ok@@write: error eacces@@write: error eacces@@listen: error eacces@@done' `
            @("read", "$Dir/beam.com", "write", "$rw/new.txt", "write", ($rw.ToUpper() + "\upper.txt"),
              "write", "$rw/../sandbox.tmp", "write", "$rw/.. /sandbox.tmp", "listen")
    }
    Remove-Item $rw -Recurse -Force -ErrorAction SilentlyContinue
}

# --allow-net=HOST,...: the resolver of beam.com and the check of each
# address, with the name server of tests/programs/dns_fake.erl (see
# tests/run.sh). A name that the list does not allow never goes to the
# name server.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*dns_fake.com' @("tests/programs/dns_fake.erl", "-o", "$Dir/dns_fake.com")
    Check "beam.com" 'wrote .*sandbox_none.com' @("tests/programs/sandbox_check.erl", "-o", "$Dir/sandbox_none.com")
    # chown() to the owner that a file already has (C28 of
    # docs/UPSTREAM.md): chown() of Cosmopolitan gives ENOSYS on Windows,
    # and the wrap gives 0 for a call that changes no owner.
    if (Test-Path (Join-Path $Dir "sandbox_none.com")) {
        $ownerFile = Join-Path $Dir "owner_check.tmp"
        Check "sandbox_none.com" 'write: ok@@owner: ok@@touch: ok@@done' @("write", $ownerFile, "owner", $ownerFile, "touch", $ownerFile)
        Remove-Item $ownerFile -ErrorAction SilentlyContinue
    }
    if ((Test-Path (Join-Path $Dir "dns_fake.com")) -and (Test-Path (Join-Path $Dir "sandbox_none.com"))) {
        $fakeExe = Join-Path $Dir "dns_fake.exe"
        Copy-Item (Join-Path $Dir "dns_fake.com") $fakeExe -Force
        $fakeOut = Join-Path $Dir "dns_fake.out"
        $fake = Start-Process -FilePath (Resolve-Path $fakeExe).Path -PassThru -NoNewWindow `
            -RedirectStandardOutput $fakeOut -RedirectStandardError "$fakeOut.err"
        $ports = $null
        for ($i = 0; $i -lt 30 -and -not $ports; $i++) {
            Start-Sleep -Seconds 1
            $m = Select-String -Path $fakeOut -Pattern '^dns_fake: (\d+) (\d+)$' -ErrorAction SilentlyContinue
            if ($m) { $ports = $m.Matches[0].Groups }
        }
        if ($ports) {
            $dns = $ports[1].Value
            $tcp = $ports[2].Value
            $env:BEAM_COM_ALLOW = "net=*.test.example:$tcp"
            $env:BEAM_COM_DNS_UPSTREAM = "127.0.0.1:$dns"
            Check "sandbox_none.com" 'connect a.test.example: ok@@connect big.test.example: ok@@connect alias.test.example: ok@@connect test.example: error nxdomain@@connect other.example: error nxdomain@@connect a.test.example: error eacces@@connect 127.0.0.2: error eacces@@udp 127.0.0.1: error eacces@@nifconnect a.test.example: ok@@nifconnect 127.0.0.2: error eacces@@nifudp 127.0.0.1: error eacces@@nifmsg a.test.example: ok@@nifmsg 127.0.0.1: error eacces@@done' `
                @("connect", "a.test.example", $tcp, "connect", "big.test.example", $tcp,
                  "connect", "alias.test.example", $tcp, "connect", "test.example", $tcp,
                  "connect", "other.example", $tcp, "connect", "a.test.example", $dns,
                  "connect", "127.0.0.2", $tcp, "udp", "127.0.0.1", $dns,
                  "nifconnect", "a.test.example", $tcp, "nifconnect", "127.0.0.2", $tcp,
                  "nifudp", "127.0.0.1", $dns, "nifmsg", "a.test.example", $tcp, "nifmsg", "127.0.0.1", $dns)
            Remove-Item Env:BEAM_COM_ALLOW, Env:BEAM_COM_DNS_UPSTREAM
        }
        Stop-Process -Id $fake.Id -Force -ErrorAction SilentlyContinue
        $asked = @(Get-Content $fakeOut -ErrorAction SilentlyContinue)
        $asked | Write-Host
        if (-not $ports -or ($asked -match 'asked (other|test)\.example$') -or
            -not ($asked -match 'asked a\.test\.example$')) {
            Write-Host "FAIL: dns_fake.com: the names that the resolver asked"
            $script:fail = 1
            $failures.Add("dns_fake.com: the names that the resolver asked")
        } else {
            Write-Host "PASS: dns_fake.com"
        }
    }
}

# The claims of docs/SANDBOX.md (tests/sandbox_claims.txt), with the
# column of Windows: see tests/run.sh. Check runs the program as
# sandbox_none.exe, so that is its own file ($SELF).
if ((Test-Path "examples") -and (Test-Path (Join-Path $Dir "sandbox_none.com"))) {
    $claims = Join-Path $Dir "claims"
    $self = Join-Path $Dir "sandbox_none.exe"
    foreach ($row in Get-Content "tests/sandbox_claims.txt") {
        if ($row -match '^#' -or $row.Trim() -eq '') { continue }
        $f = $row -split ' \| '
        if ($f.Count -ne 9) {
            Write-Host "FAIL: tests/sandbox_claims.txt: a line without 9 fields: $row"
            $script:fail = 1
            $failures.Add("tests/sandbox_claims.txt: a line without 9 fields")
            continue
        }
        Write-Host "--- claim: $($f[0])"
        $want = $f[6]
        if ($want -eq '-') {
            Write-Host "SKIP: not on this system"
            continue
        }
        Remove-Item $claims -Recurse -Force -ErrorAction SilentlyContinue
        New-Item -ItemType Directory "$claims/in/sub", "$claims/in/d", "$claims/out/d" | Out-Null
        Set-Content "$claims/in/a.txt" "a"
        Set-Content "$claims/in/sub/b.txt" "b"
        Set-Content "$claims/out/a.txt" "a"
        $allow = $f[1].Replace('$IN', "$claims/in").Replace('$OUT', "$claims/out")
        $words = @($f[2].Replace('$IN', "$claims/in").Replace('$OUT', "$claims/out").Replace('$SELF', $self) -split ' ')
        $name = $words[0]
        if ($name -eq 'run') { $name = "run $($words[1])" }
        $env:BEAM_COM_ALLOW = $allow
        Check "sandbox_none.com" "(?m)^${name}: $want`r?$" $words
        Remove-Item Env:BEAM_COM_ALLOW
    }
    Remove-Item $claims -Recurse -Force -ErrorAction SilentlyContinue
}

# Hex packages (from hex.pm, so this needs the network): see tests/run.sh.
if (Test-Path "examples") {
    Remove-Item "examples/hexweb/rebar.lock" -ErrorAction SilentlyContinue
    Check "beam.com" 'wrote .*rebar.lock@@wrote .*hexweb.com' @("examples/hexweb", "-o", "$Dir/hexweb.com")
    if (Test-Path (Join-Path $Dir "hexweb.com")) {
        Check "hexweb.com" 'hexweb: content-type application/json@@hexweb: hello BEAM.com; cowboy-[0-9.]+ cowlib-[0-9.]+ jsx-[0-9.]+ ranch-[0-9.]+' @()
    }
    Remove-Item "examples/hexweb/rebar.lock" -ErrorAction SilentlyContinue
}

# Elixir: see tests/run.sh.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*elixir_check.com' @("tests/programs/elixir_check.ex", "-o", "$Dir/elixir_check.com")
    if (Test-Path (Join-Path $Dir "elixir_check.com")) {
        Check "elixir_check.com" 'elixir: 1\.[0-9]+\.[0-9]+ on OTP 29@@args: \["a", "b c"\]@@sum: 5050@@upcase: BEAM.COM' @("a", "b c")
        Check "elixir_check.com" '\*\* \(RuntimeError\) boom' @("raise") 127
    }
    Remove-Item "examples/greeter_ex/mix.lock" -ErrorAction SilentlyContinue
    Check "beam.com" 'wrote .*greeter_ex.com' @("examples/greeter_ex", "-o", "$Dir/greeter_ex.com")
    if (Test-Path (Join-Path $Dir "greeter_ex.com")) {
        Check "greeter_ex.com" 'greeter_ex: Hello from config/config.exs \(2\)@@greeter_ex: decoded 1\.' @()
    }
    Remove-Item "examples/greeter_ex/mix.lock" -ErrorAction SilentlyContinue
    # A project that needs Mix (config/runtime.exs): a child beam.com runs
    # the Mix steps, as a port program (C16 of docs/UPSTREAM.md).
    # In CI the build takes about 5 s. The limit is for a slow runner
    # (see the limits of PhoenixCheck).
    $script:Limit = 300
    Check "beam.com" 'Mix gets the deps of tests/programs/runtime_check and makes its release \(config/runtime.exs\)@@wrote .*runtime_check.com@@applications: .*runtime_check' @("tests/programs/runtime_check", "-o", "$Dir/runtime_check.com")
    $script:Limit = 120
    Remove-Item "tests/programs/runtime_check/_build" -Recurse -Force -ErrorAction SilentlyContinue
    if (Test-Path (Join-Path $Dir "runtime_check.com")) {
        $env:RUNTIME_CHECK_GREETING = "hello from config/runtime.exs"
        Check "runtime_check.com" 'runtime_check: hello from config/runtime.exs@@runtime_check: build from config/config.exs' @()
        Remove-Item Env:RUNTIME_CHECK_GREETING
    }
    # A command line Mix project with config/runtime.exs (see tests/run.sh):
    # the builder of a plain Mix project, a warning, and main/1. With
    # --tool mix-release, the build stops and writes no file.
    $plain = 'only the builder of a plain Mix project reads the escript main_module of mix.exs'
    Remove-Item (Join-Path $Dir "escript_never.com") -ErrorAction SilentlyContinue
    Check "beam.com" "warning: tests/programs/escript_check: $plain@@the program does not have config/runtime.exs@@wrote .*escript_check.com" @("tests/programs/escript_check", "-o", "$Dir/escript_check.com")
    Remove-Item "tests/programs/escript_check/_build" -Recurse -Force -ErrorAction SilentlyContinue
    if (Test-Path (Join-Path $Dir "escript_check.com")) {
        Check "escript_check.com" 'escript_check: args \["a", "b"\]@@escript_check: greeting none' @("a", "b")
    }
    Check "beam.com" "$plain, and the project needs Mix \(--tool mix-release\)" @("tests/programs/escript_check", "--tool", "mix-release", "-o", "$Dir/escript_never.com") 1
    Remove-Item "tests/programs/escript_check/_build" -Recurse -Force -ErrorAction SilentlyContinue
    if (Test-Path (Join-Path $Dir "escript_never.com")) { Fail "beam.com --tool mix-release: wrote escript_never.com" }
}

# The programs of the zip (see tests/run.sh): ZipPrograms NAME PROG
# PATTERN [ARGS] builds a copy of tests/programs/zip_programs with PROG as
# priv/bin/prog.exe into DIR/NAME.com. On Windows, a program of the zip
# runs from its copy CACHE/bin/SHA256/prog.exe.
$zipSrc = (Resolve-Path "tests/programs/zip_programs").Path
function ZipPrograms($Name, $Prog, $Pattern, [string[]]$Extra = @()) {
    $work = Join-Path $Dir $Name
    Remove-Item $work, (Join-Path $Dir "$Name.com") -Recurse -Force -ErrorAction SilentlyContinue
    Copy-Item $zipSrc $work -Recurse
    Remove-Item (Join-Path $work "_build") -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory (Join-Path $work "priv/bin") -Force | Out-Null
    Copy-Item $Prog (Join-Path $work "priv/bin/prog.exe")
    $script:Limit = 300
    Check "beam.com" $Pattern (@($work) + $Extra + @("-o", "$Dir/$Name.com"))
    $script:Limit = 120
    RemoveWork $work
}
# The cache in DIR, with the drive as /D/ (the paths of Cosmopolitan).
function ZipCache {
    $full = (Resolve-Path $Dir).Path
    "/" + $full.Substring(0, 1) + ($full.Substring(2) -replace '\\', '/') + "/zip-cache"
}
if (Test-Path "examples") {
    $zcache = ZipCache
    $zcacheWin = Join-Path (Resolve-Path $Dir).Path "zip-cache"
    Remove-Item $zcacheWin -Recurse -Force -ErrorAction SilentlyContinue
    $env:BEAM_COM_CACHE = $zcache
    $whoamiExe = Join-Path $env:SystemRoot "System32\whoami.exe"
    $who = [regex]::Escape((& $whoamiExe | Out-String).Trim())
    $zprog = "/zip/lib/zip_programs-0.1.0/priv/bin/prog.exe"
    ZipPrograms "zip_rel" $whoamiExe 'Mix gets the deps of .*zip_rel and makes its release \(config/runtime.exs\)@@wrote .*zip_rel.com'
    ZipPrograms "zip_plain" $whoamiExe 'wrote .*zip_plain.com' @("--tool", "mix")
    # The Mix tools of the builds can write in the cache.
    Remove-Item $zcacheWin -Recurse -Force -ErrorAction SilentlyContinue
    $zline = "zip_programs: zip port 0 $who \(@@zip_programs: zip cmd 0 $who \("
    if (Test-Path (Join-Path $Dir "zip_rel.com")) {
        Check "zip_rel.com" "$zline@@$([regex]::Escape($zprog)) runs from .*zip-cache/bin/[0-9a-f]{64}/prog\.exe" @()
        $copies = @(Get-ChildItem (Join-Path $zcacheWin "bin") -Recurse -File)
        $before = if ($copies.Count -eq 1) { $copies[0].LastWriteTimeUtc } else { $null }
        Check "zip_rel.com" $zline @()
        $after = @(Get-ChildItem (Join-Path $zcacheWin "bin") -Recurse -File)
        if ($copies.Count -ne 1 -or $after.Count -ne 1 -or $after[0].LastWriteTimeUtc -ne $before) {
            Fail "zip_rel.com: not one copy in $zcacheWin, or the second run wrote it again"
        } else {
            Write-Host "PASS: zip_rel.com: one copy, and the second run used it: $($after[0].FullName)"
        }
        # Two runs at the same time make the first copy.
        Remove-Item $zcacheWin -Recurse -Force -ErrorAction SilentlyContinue
        $exe = (Resolve-Path (Join-Path $Dir "zip_rel.exe")).Path
        $runs = foreach ($i in 1, 2) {
            Start-Process -FilePath $exe -PassThru -NoNewWindow -RedirectStandardOutput "$exe.$i.out" -RedirectStandardError "$exe.$i.err"
        }
        $ok = $true
        foreach ($i in 1, 2) {
            if (-not $runs[$i - 1].WaitForExit(120000)) { $runs[$i - 1].Kill($true); $ok = $false }
            $text = (Get-Content "$exe.$i.out", "$exe.$i.err" -Raw -ErrorAction SilentlyContinue) -join "`n"
            Write-Host $text
            if ($text -notmatch "zip_programs: zip cmd 0 $who \(") { $ok = $false }
            Remove-Item "$exe.$i.out", "$exe.$i.err" -ErrorAction SilentlyContinue
        }
        $files = @(Get-ChildItem (Join-Path $zcacheWin "bin") -Recurse -File -Force)
        if ($ok -and $files.Count -eq 1 -and $files[0].Name -eq "prog.exe") {
            Write-Host "PASS: zip_rel.com: two runs at the same time, one copy"
        } else {
            Fail "zip_rel.com: two runs at the same time (files: $($files.Name -join ', '))"
        }
        # The sandbox: --allow-run with the /zip path of the program.
        $env:BEAM_COM_ALLOW = "read;run=whoami"
        Check "zip_rel.com" "$([regex]::Escape($zprog)): --allow-run does not name this program@@zip_programs: zip port error :eacces" @()
        $env:BEAM_COM_ALLOW = "read;run=$zprog"
        Check "zip_rel.com" "$zline@@--allow-run: $([regex]::Escape($zprog)) is .*zip-cache/bin/" @()
        Remove-Item Env:BEAM_COM_ALLOW
    }
    if (Test-Path (Join-Path $Dir "zip_plain.com")) {
        Check "zip_plain.com" "zip_programs: priv port 0 $who \(@@zip_programs: priv cmd 0 $who \(@@$zline" @()
    }
    Remove-Item Env:BEAM_COM_CACHE
    RemoveWork $zcacheWin
    Remove-Item (Join-Path $Dir "zip_rel.com"), (Join-Path $Dir "zip_rel.exe"), (Join-Path $Dir "zip_plain.com"), (Join-Path $Dir "zip_plain.exe") -ErrorAction SilentlyContinue
}

# The tools (see tests/run.sh), as the first argument of beam.com, and
# by the name of the file (mix.com, elixir.com: hard links to beam.com,
# as a copy).
$escript = Join-Path ([System.IO.Path]::GetTempPath()) "beam_com_tools.escript"
Set-Content -Path $escript -Encoding ascii -Value @(
    '#!/usr/bin/env escript',
    '%%! +S 1 -escript main tools_escript',
    '-module(tools_escript).',
    '-export([main/1]).',
    'main(Args) -> io:format("escript: ~p ~p~n", [Args, erlang:system_info(schedulers)]).')
Check "beam.com" 'escript: \["a","b c"\] 1' @("escript", $escript, "a", "b c")
Check "beam.com" '(?m)^55\r?$' @("elixir", "-e", "IO.puts(Enum.sum(1..10))")
# mkdir() of a path that ends with ".." (C89 of docs/UPSTREAM.md).
Check "beam.com" '(?m)^file_names_check: ok' @("tests/programs/file_names_check.erl")
# The compiler and make, with the console of this script and as the first
# program of a new console (C102 and C103 of docs/UPSTREAM.md).
$consoleDir = Join-Path $Dir "console_check"
New-Item -ItemType Directory -Path $consoleDir -Force | Out-Null
$env:BEAM_COM_ERL = "1"
Check "beam.com" '(?m)^compiled$' @("-noshell", "-eval", "[Dir] = init:get_plain_arguments(), {ok, _} = compile:file('tests/programs/console_check', [{outdir, Dir}]), io:format('compiled~n'), halt().", "-extra", $consoleDir)
Check "beam.com" '(?m)^console_check: the console of another program: ok@@(?m)^console_check: a new console: ok@@(?m)^console_check: ok' @("-noshell", "-pa", $consoleDir, "-s", "console_check")
Remove-Item Env:BEAM_COM_ERL
Remove-Item $consoleDir -Recurse -Force
foreach ($t in @("mix", "elixir")) {
    New-Item -ItemType HardLink -Path (Join-Path $Dir "$t.com") -Target (Join-Path $Dir "beam.com") -Force | Out-Null
}
# Phoenix (see tests/run.sh): a new app with no database, in one file
# with no Mix task first, and the start page and the digested CSS of the
# file. On Windows, the builder chooses the programs of tailwind and
# esbuild for Windows (beam_com_mix), git.exe gets the git deps, and
# the release has the priv of the app through a link to a directory
# (C54 of docs/UPSTREAM.md).
function PhoenixCheck {
    $phx = Join-Path ([System.IO.Path]::GetTempPath()) ("beam_com_phx_" + [System.Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $phx | Out-Null
    Push-Location $phx
    Check "mix.com" 'hex' @("local.hex", "--force") -Net
    # A fixed phx_new: a new version can give other deps (the pattern
    # below names the git deps). Keep it equal to tests/run.sh.
    Check "mix.com" 'phx_new' @("archive.install", "hex", "phx_new", "1.8.17", "--force") -Net
    Check "mix.com" 'creating hello/mix.exs' @("phx.new", "hello", "--no-ecto", "--no-install")
    $out = Join-Path $Dir "hello.com"
    if (Test-Path "hello") {
        Set-Location hello
        # Mix gets and compiles the deps, and downloads the asset programs:
        # about 5 minutes in CI. The limits fit in the time of the job
        # (timeout-minutes of .github/workflows/build.yml): 2 tries of
        # 10 minutes, and the other checks.
        $script:Limit = 600
        Check "beam.com" ('Mix gets the deps of \. and makes its release \(config/runtime.exs, deps that are not Hex packages: heroicons daisyui' +
            '@@tailwind for Windows: .*tailwind-windows-x64-.*\.exe@@esbuild for Windows: .*esbuild-win32-x64-.*\.exe' +
            '@@Check your digested files@@wrote .*hello.com@@applications: .*hello .*phoenix') @(".", "-o", $out) -Net -Tries 2
        $script:Limit = 120
    }
    # The tailwind program of the build (one file of Bun, which reads its
    # own file) in priv of a program: it runs from its copy in the cache.
    $tw = @(Get-ChildItem (Join-Path $phx "hello/_build") -Filter "tailwind-*" -File -ErrorAction SilentlyContinue)
    Pop-Location
    if (Test-Path $out) { PhoenixServe $out }
    if ($tw.Count -gt 0) {
        $env:BEAM_COM_CACHE = (ZipCache) + "-tw"
        ZipPrograms "zip_tw" $tw[0].FullName 'Mix gets the deps of .*zip_tw and makes its release@@wrote .*zip_tw.com'
        if (Test-Path (Join-Path $Dir "zip_tw.com")) {
            # The output of tailwind has the escapes of the colors.
            Check "zip_tw.com" 'zip_programs: zip port 0 .*tailwindcss .*v4@@zip_programs: zip cmd 0 .*tailwindcss .*v4@@runs from .*zip-cache-tw/bin/' @("--help")
            Check "zip_tw.com" 'zip_programs: zip port 0 .*tailwindcss .*v4@@zip_programs: zip cmd 0 .*tailwindcss .*v4' @("--help")
        }
        Remove-Item Env:BEAM_COM_CACHE
        RemoveWork (Join-Path (Resolve-Path $Dir).Path "zip-cache-tw")
        Remove-Item (Join-Path $Dir "zip_tw.com"), (Join-Path $Dir "zip_tw.exe") -ErrorAction SilentlyContinue
    } elseif (Test-Path $out) {
        Fail "Phoenix: no _build/tailwind-* for the check of a program of the zip"
    }
    RemoveWork $phx
}

# PhoenixServe FILE: start the release in FILE, and get its start page
# and the digested CSS of the page. The endpoint of a new app listens on
# the IPv6 address "::", and on Windows such a socket gets no IPv4
# connection (IPV6_V6ONLY). Thus the check uses localhost (::1).
function PhoenixServe($File) {
    Write-Host "==> hello.com"
    $exe = $File -replace '\.com$', '.exe'
    Copy-Item $File $exe -Force
    $env:PHX_SERVER = "true"
    $env:PORT = "4124"
    $env:SECRET_KEY_BASE = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
    $log = "$exe.log"
    $since = Get-Date
    $p = Start-Process -FilePath $exe -PassThru -WindowStyle Hidden -RedirectStandardOutput $log -RedirectStandardError "$log.err"
    Remove-Item Env:PHX_SERVER, Env:PORT, Env:SECRET_KEY_BASE
    $started = try { $p.StartTime } catch { $since }
    $known = @{}
    $page = $null
    for ($i = 1; $i -le 60; $i++) {
        Start-Sleep -Seconds 1
        Watch $p.Id $started $known
        try {
            $r = Invoke-WebRequest -UseBasicParsing http://localhost:4124/ -TimeoutSec 5
            if ($r.Content -match 'Phoenix Framework') { $page = $r.Content; break }
        } catch { }
    }
    $css = if ($page) { [regex]::Match($page, '/assets/css/app-[0-9a-f]+\.css[^"]*').Value } else { "" }
    $code = 0
    if ($css) {
        try { $code = (Invoke-WebRequest -UseBasicParsing "http://localhost:4124$css" -TimeoutSec 10).StatusCode } catch { }
    }
    # Stop the program and each process that it started.
    Watch $p.Id $started $known
    try { $p.Kill($true) } catch { }
    [void]$p.WaitForExit(10000)
    StopLeft $known "hello.com"
    if ($page -and $code -eq 200) {
        Write-Host "PASS: hello.com serves the start page and $css (after $i s)"
    } else {
        Get-Content $log, "$log.err" -Tail 20 -ErrorAction SilentlyContinue | Write-Host
        Write-Host "FAIL: hello.com did not serve the start page and its digested CSS"
        $script:fail = 1
        $script:failures.Add("hello.com: no start page or digested CSS on http://localhost:4124/ (CSS: '$css', status $code)")
    }
    Remove-Item $exe, $log, "$log.err" -ErrorAction SilentlyContinue
}

if (Test-Path (Join-Path $Dir "elixir.com")) {
    Check "elixir.com" '(?m)^55\r?$' @("-e", "IO.puts(Enum.sum(1..10))")
    $work = Join-Path ([System.IO.Path]::GetTempPath()) ("beam_com_mix_" + [System.Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $work | Out-Null
    Push-Location $work
    Check "mix.com" 'creating mix.exs' @("new", "hello")
    Set-Location hello
    Check "mix.com" '2 passed' @("test")
    Pop-Location
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
    if (Test-Path "examples") { PhoenixCheck }
    Remove-Item (Join-Path $Dir "mix.com"), (Join-Path $Dir "elixir.com") -ErrorAction SilentlyContinue
}

# An application with an entry (toolbox): see tests/run.sh. The priv and
# peer commands run a shell script and a port program; they are tested
# on the other systems.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*toolbox.com@@applications: beam_com_script kernel stdlib' @("examples/toolbox", "-o", "$Dir/toolbox.com")
    if (Test-Path (Join-Path $Dir "toolbox.com")) {
        Check "toolbox.com" '(?m)^toolbox: Hello, Ana\r?$' @("greet", "Ana")
        Check "toolbox.com" 'toolbox: usage: ' @("nosuch") 2
        # erl mode (BEAM_COM_ERL=1): the arguments are for erl.
        $env:BEAM_COM_ERL = "1"
        Check "toolbox.com" '(?m)^1\r?$' @("+S", "1", "-noinput", "-eval", "erlang:display(erlang:system_info(schedulers)), halt().")
        Remove-Item Env:BEAM_COM_ERL
    }
    Check "beam.com" 'wrote .*toolbox2.com' @("examples/toolbox", "--main", "toolbox_cli", "-o", "$Dir/toolbox2.com")
    Check "beam.com" 'toolbox_english does not export main/1' @("examples/toolbox", "--main", "toolbox_english", "-o", "$Dir/never.com") 1
}

# WebAssembly: wasm_check, and a WASI program in Go (made by CI).
$wasm = 'wasm: add\(40, 2\) = 42@@wasm: trap: @@wasm: memory ok@@hello from wasi@@wasm: wasi exit code 7'
$go = 'go: hello from wasip1, args \[one two\]@@go: BEAM_COM=1@@go: read back "written by go"@@exited with 0'
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*wasm_check.b.com' @("tests/programs/wasm_check.erl", "-o", "$Dir/wasm_check.b.com")
    if (Test-Path (Join-Path $Dir "wasm_check.b.com")) {
        Check "wasm_check.b.com" $wasm @()
        if (Test-Path (Join-Path $Dir "hello_go.wasm")) {
            Check "wasm_check.b.com" $go @("$Dir/hello_go.wasm", "one", "two")
        }
    }
}

# The behavior tests of the wasm application.
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*wasm_tests.b.com' @("tests/programs/wasm_tests.erl", "-o", "$Dir/wasm_tests.b.com")
    if (Test-Path (Join-Path $Dir "wasm_tests.b.com")) {
        Check "wasm_tests.b.com" 'wasm_tests: all [0-9]+ passed' @()
    }
}

# NIF libraries in WebAssembly (docs/NIFS.md), as in run.sh: the AOT file
# or the .wasm, then the interpreter (BEAM_COM_NIF_AOT=0).
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*nif_check.com' @("tests/programs/nif_check", "--main", "nif_check", "-o", "$Dir/nif_check.com")
    if (Test-Path (Join-Path $Dir "nif_check.com")) {
        $env:BEAM_COM_NIF_DEBUG = "1"
        Check "nif_check.com" "nif_wasm: .*nif_check\.($half\.aot|wasm)@@nif_check: all [0-9]+ passed" @()
        $env:BEAM_COM_NIF_AOT = "0"
        Check "nif_check.com" 'nif_wasm: .*nif_check\.wasm@@nif_check: all [0-9]+ passed' @()
        Remove-Item Env:BEAM_COM_NIF_DEBUG, Env:BEAM_COM_NIF_AOT
    }
}

# Native NIF objects (docs/NIFS.md), as in run.sh: load_nif/2 loads
# priv/native_nif_check.x86_64.o from the zip of the program. On x86_64,
# the loader also changes the TLS instructions of the object (the TLS slot
# of the thread). The native half of Windows on ARM64 loads the aarch64
# object (the variable half above).
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*native_nif_check.com' @("tests/programs/native_nif_check", "--main", "native_nif_check", "-o", "$Dir/native_nif_check.com")
    if (Test-Path (Join-Path $Dir "native_nif_check.com")) {
        $env:BEAM_COM_NIF_DEBUG = "1"
        Check "native_nif_check.com" "nif_native: .*native_nif_check\.$half\.o@@native_nif_check: all [0-9]+ passed" @()
        Remove-Item Env:BEAM_COM_NIF_DEBUG
    }
}

# Assemble OUT BASE COUNT SPECS: OUT from BASE and the COUNT files of the
# specs (NAME=FILE, or PREFIX/=DIR for each file of DIR), with
# scripts/assemble.erl, as in tests/run.sh.
function Assemble($Out, $Base, $Count, [string[]]$Specs) {
    $leaf = Split-Path $Out -Leaf
    Check "beam.com" "(?m)assemble: wrote .*$([regex]::Escape($leaf)): [0-9]+ bytes, the length of the start; new files: $Count\r?$" (@("scripts/assemble.erl", "--", $Base, $Out) + $Specs)
}

# The count of the regular files of each directory.
function FileCount([string[]]$Dirs) {
    return @(Get-ChildItem -Recurse -File $Dirs).Count
}

# The NIFs of the store as native NIF objects (tests/run.sh): vix,
# rusty_csv and ex_pdfium, and the NIF files of tailwind.com, from
# store_nifs.tar.gz of CI, with nif_needs.com.
$StoreNifs = Join-Path $Dir "store_nifs.tar.gz"
if ((Test-Path "examples") -and (Test-Path $StoreNifs)) {
    $Store = Join-Path $Dir "store_nifs"
    if (Test-Path $Store) { Remove-Item -Recurse -Force $Store }
    New-Item -ItemType Directory -Force -Path $Store | Out-Null
    tar -xzf $StoreNifs -C $Store
    Copy-Item (Join-Path $Store "nif_needs.com") (Join-Path $Dir "nif_needs.com") -Force
    # nif_needs.com is a C program: it does not start its aarch64 half
    # itself. On ARM64, the loader runs that half with the aarch64 objects.
    $needsHalf = if ($arm64 -and (Test-Path (Join-Path $Dir "ape-arm64.exe"))) { "aarch64" } else { "x86_64" }
    $Objects = @(Get-ChildItem -Recurse -File -Filter "*.$needsHalf.o" (Join-Path $Store "nifs") | Sort-Object FullName | ForEach-Object { $_.FullName })
    $needsOk = "libex_pdfium\.$needsHalf\.o: ok@@librustycsv\.$needsHalf\.o: ok@@vix\.$needsHalf\.o: ok@@libtailwind_nif\.$needsHalf\.o: ok"
    if ($needsHalf -eq "aarch64") {
        Check "ape-arm64.exe" $needsOk (@((Join-Path $Dir "nif_needs.com")) + $Objects)
    } else {
        Check "nif_needs.com" $needsOk $Objects
    }
    $Priv = "tests/programs/store_nif_check/priv"
    if (Test-Path $Priv) { Remove-Item -Recurse -Force $Priv }
    New-Item -ItemType Directory -Force -Path $Priv | Out-Null
    # Each file of nifs/APP-VSN, at its path in priv/ (native/ of two
    # packages goes into one directory). The NIF files with a file SOURCE
    # (tailwind.com) are for tailwind_check.
    Get-ChildItem -Directory (Join-Path $Store "nifs") | ForEach-Object {
        $pkg = $_.FullName
        if (Test-Path (Join-Path $pkg "SOURCE")) { return }
        Get-ChildItem -Recurse -File $pkg | ForEach-Object {
            $to = Join-Path $Priv $_.FullName.Substring($pkg.Length + 1)
            New-Item -ItemType Directory -Force -Path (Split-Path $to -Parent) | Out-Null
            Copy-Item -Force $_.FullName $to
        }
    }
    $StoreOk = 'store_nif_check: vix ok@@store_nif_check: rustycsv ok@@store_nif_check: ex_pdfium ok@@store_nif_check: all 3 passed'
    Check "beam.com" 'wrote .*store_nif_check.com' @("tests/programs/store_nif_check", "--main", "store_nif_check", "-o", "$Dir/store_nif_check.com")
    if (Test-Path (Join-Path $Dir "store_nif_check.com")) {
        Check "store_nif_check.com" $StoreOk @()
    }
    # The same program, assembled by hand (scripts/assemble.erl): the
    # program with no objects, and then the objects as new files of its
    # zip, as a server streams it.
    $Base = Join-Path $Dir "store_nif_base"
    if (Test-Path $Base) { Remove-Item -Recurse -Force $Base }
    New-Item -ItemType Directory -Force -Path $Base | Out-Null
    Copy-Item -Recurse "tests/programs/store_nif_check/src" $Base
    Check "beam.com" 'wrote .*store_nif_base.com' @($Base, "--main", "store_nif_check", "-o", "$Dir/store_nif_base.com")
    Assemble "$Dir/store_nif_hand.com" "$Dir/store_nif_base.com" (FileCount @($Priv)) @("lib/store_nif_check-1.0.0/priv/=$Priv")
    if (Test-Path (Join-Path $Dir "store_nif_hand.com")) {
        Check "store_nif_hand.com" $StoreOk @()
    }
    # A beam.com assembled from parts, and the Elixir programs of the
    # three packages from hex.pm and of tailwind.com from git
    # (tests/run.sh).
    # The license texts of the parts (PDFium) go into licenses/.
    # parts.txt gives the files of each package ("PKG PREFIX/=DIR").
    $Specs = @()
    $PartSpecs = @()
    foreach ($line in Get-Content (Join-Path $Store "parts.txt")) {
        if (-not $line) { continue }
        $pkg, $spec = $line -split ' ', 2
        $name, $from = $spec -split '=', 2
        $Specs += "$name=$(Join-Path $Store $from)"
        $PartSpecs += "$($pkg):$name=$(Join-Path $Store $from)"
    }
    Assemble "$Dir/beam_nifs.com" "$Dir/beam.com" (FileCount @((Join-Path $Store "nifs"), (Join-Path $Store "licenses"))) $Specs
    # The same program from the segments that the FIFO beam.com streams
    # (tests/run.sh).
    $Parts = Join-Path $Dir "program_parts"
    if (Test-Path $Parts) { Remove-Item -Recurse -Force $Parts }
    Check "beam.com" 'the program of ex_pdfium\.rusty_csv\.tailwind\.vix has [0-9]+ bytes' (@("scripts/assemble.erl", "--", "--parts", "$Dir/beam.com", $Parts, "0123abc", "beam.com/p/") + $PartSpecs)
    foreach ($set in @("ex_pdfium.rusty_csv.tailwind.vix", "rusty_csv")) {
        $joined = Join-Path $Dir "beam_p_$set.com"
        if (Test-Path $joined) { Remove-Item -Force $joined }
        $list = Join-Path $Parts "beam-p.plus.$set.txt"
        if (-not (Test-Path $list)) { continue }
        $outStream = [System.IO.File]::Create($joined)
        try {
            foreach ($url in Get-Content $list) {
                $inStream = [System.IO.File]::OpenRead((Join-Path $Parts ($url -replace '^beam\.com/p/', '')))
                try { $inStream.CopyTo($outStream) } finally { $inStream.Dispose() }
            }
        } finally { $outStream.Dispose() }
    }
    $Whole = Join-Path $Dir "beam_p_ex_pdfium.rusty_csv.tailwind.vix.com"
    if ((Test-Path (Join-Path $Dir "beam_nifs.com")) -and (Test-Path $Whole) -and
        ((Get-FileHash (Join-Path $Dir "beam_nifs.com")).Hash -eq (Get-FileHash $Whole).Hash)) {
        Write-Host "PASS: the segments of ex_pdfium.rusty_csv.tailwind.vix are beam_nifs.com"
    } else {
        Write-Host "FAIL: the segments of ex_pdfium.rusty_csv.tailwind.vix are not beam_nifs.com"
        $script:fail = 1
        $failures.Add("assemble.erl --parts: the segments are not the bytes of beam_nifs.com")
    }
    if (Test-Path (Join-Path $Dir "beam_p_rusty_csv.com")) {
        Check "beam_p_rusty_csv.com" '(?m)NIF files   : .*rusty_csv-' @("--version")
    }
    if (Test-Path (Join-Path $Dir "beam_nifs.com")) {
        Check "beam_nifs.com" 'NIF files   : .*ex_pdfium-.* rusty_csv-.* tailwind-.* \(git https://github\.com/sntran/tailwind\.com commit=.*\) vix-' @("--version")
        Check "beam_nifs.com" '(?m)^licenses: pdfium' @("-noshell", "-eval", 'true = filelib:is_regular("/zip/licenses/pdfium/pdfium.txt"), io:format("licenses: pdfium~n"), halt().')
        foreach ($p in @("vix_check", "rusty_csv_check", "ex_pdfium_check", "tailwind_check")) {
            $src = Join-Path $Dir $p
            if (Test-Path $src) { Remove-Item -Recurse -Force $src }
            Copy-Item -Recurse "tests/programs/$p" $src
            # A build compiles the package and its deps: more time.
            $script:Limit = 600
            Check "beam_nifs.com" "wrote .*$p.com" @($src, "-o", "$Dir/$p.com") -Net
            $script:Limit = 120
            if (Test-Path (Join-Path $Dir "$p.com")) {
                Check "$p.com" "(?m)^$($p): ok" @()
            }
        }
    }
} elseif (Test-Path "examples") {
    Write-Host "SKIP: store_nif_check.com (no $StoreNifs)"
}

# The interpreter: beam-emu.com (beam.com has the JIT).
if (Test-Path (Join-Path $Dir "beam-emu.com")) {
    Check "beam-emu.com" 'Emulator    : emu@@OS type     : unix/windows' @("--version")
    if (Test-Path "examples") {
        Check "beam-emu.com" 'wrote .*hashsum.emu.com' @("examples/hashsum.erl", "-o", "$Dir/hashsum.emu.com")
        if (Test-Path (Join-Path $Dir "hashsum.emu.com")) {
            Check "hashsum.emu.com" '(?m)^ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc$' @("abc")
        }
        Check "beam-emu.com" 'wrote .*greeter.emu.com' @("examples/greeter", "-o", "$Dir/greeter.emu.com")
        if (Test-Path (Join-Path $Dir "greeter.emu.com")) {
            Check "greeter.emu.com" $patterns["greeter"] @()
        }
        Check "beam-emu.com" 'wrote .*wasm_tests.emu.com' @("tests/programs/wasm_tests.erl", "-o", "$Dir/wasm_tests.emu.com")
        if (Test-Path (Join-Path $Dir "wasm_tests.emu.com")) {
            Check "wasm_tests.emu.com" 'wasm_tests: all [0-9]+ passed' @()
        }
        Check "beam-emu.com" 'wrote .*script_check.emu.com' @("tests/programs/script_check.erl", "-o", "$Dir/script_check.emu.com")
        if (Test-Path (Join-Path $Dir "script_check.emu.com")) {
            Check "script_check.emu.com" '(?m)argc 2@@(?m)^arg b c$@@(?m)^arg 日本$' @("args", "b c", "日本")
            Check "script_check.emu.com" 'exception error: \{boom,42\}' @("raise") 127
            Check "script_check.emu.com" 'halting 3' @("halt", "3") 3
            Check "script_check.emu.com" '(?m)^line 100000$@@(?m)^last line$' @("big")
        }
        Check "beam-emu.com" 'wrote .*crypto_check.emu.com' @("tests/programs/crypto_check", "-o", "$Dir/crypto_check.emu.com")
        if (Test-Path (Join-Path $Dir "crypto_check.emu.com")) {
            Check "crypto_check.emu.com" $patterns["crypto_check"] @()
        }
    }
}

# The SHA-1 check of the git client: the helper git_sha1dc in the file
# (c_src/cosmo/beam_com_sha1dc.c) finds the SHA-1 collisions.
if (Test-Path "examples") {
    Check "beam.com" 'git_sha1dc_check: 4 vectors have the mark, the good objects pass' @("escript", "tests/programs/git_sha1dc_check.escript")
}

# The SSH agent of Windows OpenSSH: the git client connects to its named
# pipe through ssh_agent_bridge (c_src/cosmo/beam_com_agent.c). The check
# starts the service ssh-agent (a runner of CI is an administrator), and
# adds a new key without a passphrase. At its end, it removes the key and
# puts back the start type and the state of the service.
if (Test-Path "examples") {
    $agent = Get-Service ssh-agent -ErrorAction SilentlyContinue
    if (-not $agent) {
        Skip "ssh_agent_check: there is no service ssh-agent"
    } else {
        $agentType = $agent.StartType
        $agentRan = $agent.Status -eq 'Running'
        $key = Join-Path ([System.IO.Path]::GetTempPath()) "beam_com_agent_key"
        $keyAdded = $false
        try {
            $agentReady = $false
            try {
                if ($agentType -eq 'Disabled') { Set-Service ssh-agent -StartupType Manual -ErrorAction Stop }
                Start-Service ssh-agent -ErrorAction Stop
                $agentReady = $true
            } catch {
                Skip "ssh_agent_check: the service ssh-agent does not start ($_)"
            }
            if ($agentReady) {
                Remove-Item $key, "$key.pub" -ErrorAction SilentlyContinue
                & ssh-keygen.exe -q -t ed25519 -N ([string]::Empty) -C beam_com_agent_check -f $key
                if ($LASTEXITCODE -ne 0) { throw "ssh-keygen exited with $LASTEXITCODE" }
                # Before ssh-add: a stop after the add must also remove the key.
                $keyAdded = $true
                & ssh-add.exe $key 2>&1 | Write-Host
                if ($LASTEXITCODE -ne 0) { throw "ssh-add exited with $LASTEXITCODE" }
                Check "beam.com" 'ssh_agent_check: [0-9]+ keys, the key signs' @("escript", "tests/programs/ssh_agent_check.escript", '\\.\pipe\openssh-ssh-agent', "$key.pub")
            }
        } catch {
            Fail "ssh_agent_check: $_"
        } finally {
            if ($keyAdded) { & ssh-add.exe -d $key 2>&1 | Write-Host }
            Remove-Item $key, "$key.pub" -ErrorAction SilentlyContinue
            if (-not $agentRan) { Stop-Service ssh-agent -ErrorAction SilentlyContinue }
            if ($agentType -eq 'Disabled') { Set-Service ssh-agent -StartupType Disabled -ErrorAction SilentlyContinue }
        }
    }
}

# SQLite (in beam.com).
$sqlite = 'sqlite: version 3@@sqlite: json \["alpha","beta","gamma"\]@@sqlite: 3 rows in '
if (Test-Path "examples") {
    Check "beam.com" 'wrote .*sqlite_check.b.com' @("tests/programs/sqlite_check.erl", "-o", "$Dir/sqlite_check.b.com")
    if (Test-Path (Join-Path $Dir "sqlite_check.b.com")) {
        Check "sqlite_check.b.com" ($sqlite + ':memory:') @()
        Remove-Item (Join-Path $Dir "test.db") -ErrorAction SilentlyContinue
        # A relative path: the Unix VFS of SQLite takes a path with a drive
        # (D:\...) as a relative path (README, "Known limits").
        $db = (Resolve-Path -Relative $Dir) + "/test.db"
        Check "sqlite_check.b.com" ($sqlite + [regex]::Escape($db)) @($db)
    }
    if (Test-Path (Join-Path $Dir "beam-emu.com")) {
        Check "beam-emu.com" 'wrote .*sqlite_check.emu.com' @("tests/programs/sqlite_check.erl", "-o", "$Dir/sqlite_check.emu.com")
        if (Test-Path (Join-Path $Dir "sqlite_check.emu.com")) {
            Check "sqlite_check.emu.com" ($sqlite + ':memory:') @()
        }
    }
}
if ($fail -ne 0) {
    Write-Host "==> Failed checks:"
    $failures | ForEach-Object { Write-Host "  $_" }
} else {
    Write-Host "==> All checks passed"
}
exit $fail
