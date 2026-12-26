param([int]$Count = 40, [string]$Mode = "handles")
$log = Join-Path (Get-Location).Path "trace.log"
if ($Mode -eq "trace") { $env:CONSOLE_TRACE = $log }
$env:BEAM_COM_ERL = "1"
$env:BEAM_COM_VERBOSE = "1"
Get-ChildItem bin
if (-not (Test-Path bin\beam.exe)) { Copy-Item bin\beam.com bin\beam.exe }
$exe = (Resolve-Path bin\beam.exe).Path
$dir = Join-Path (Resolve-Path bin).Path "console_check"
New-Item -ItemType Directory -Force $dir | Out-Null
& $exe -noshell -eval "[Dir] = init:get_plain_arguments(), {ok, _} = compile:file('tests/programs/console_check', [{outdir, Dir}]), halt()." -extra $dir
$cdb = "C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe"
Write-Host "cdb: $(Test-Path $cdb)"
$hangs = 0
for ($n = 1; $n -le $Count; $n++) {
    Remove-Item $log -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $env:TEMP "console_notes.*") -ErrorAction SilentlyContinue
    $t = Get-Date
    $p = Start-Process -PassThru -NoNewWindow -FilePath $exe -ArgumentList @("-noshell", "-pa", $dir, "-s", "console_check") -RedirectStandardOutput out.txt -RedirectStandardError err.txt
    $null = $p.Handle
    if ($p.WaitForExit(60000)) {
        $ms = [int]((Get-Date) - $t).TotalMilliseconds
        if ($p.ExitCode -ne 0 -or $n % 10 -eq 1) { Write-Host "start ${n}: status $($p.ExitCode), $ms ms" }
        if ($p.ExitCode -ne 0) { Get-Content out.txt, err.txt | Select-Object -Last 40 }
        continue
    }
    $hangs++
    Write-Host "HANG: start $n"
    Get-Content out.txt, err.txt | Select-Object -Last 20
    Get-CimInstance Win32_Process | Where-Object { $_.CreationDate -ge $t.AddSeconds(-1) } |
        ForEach-Object { "{0} parent {1} {2} [{3}]" -f $_.ProcessId, $_.ParentProcessId, $_.Name, $_.CommandLine }
    foreach ($d in Get-ChildItem $env:TEMP -Filter "console_check.*" -Directory) {
        Get-ChildItem $d.FullName | ForEach-Object { "{0} {1} {2}" -f $_.LastWriteTime.ToString("HH:mm:ss.fff"), $_.Length, $_.FullName }
    }
    foreach ($f in Get-ChildItem $env:TEMP -Filter "console_notes.*") { Write-Host "== $($f.Name)"; Get-Content $f.FullName | ForEach-Object { if ($_.Length -gt 900) { $_.Substring(0, 900) } else { $_ } } }
    $child = Get-CimInstance Win32_Process | Where-Object { $_.Name -eq "beam.exe" -and $_.ProcessId -ne $p.Id -and $_.CreationDate -ge $t }
    foreach ($c in @($child) + @(Get-CimInstance Win32_Process | Where-Object { $_.CreationDate -ge $t -and $_.Name -eq "conhost.exe" })) {
        $q = Start-Process -PassThru -NoNewWindow -FilePath tests\con1\pipes.exe -ArgumentList $c.ProcessId -RedirectStandardOutput pipes.txt
        $null = $q.Handle
        if (-not $q.WaitForExit(20000)) { "pipes.exe: no end"; $q.Kill() }
        Get-Content pipes.txt
        if ($c.Name -eq "beam.exe") {
            Remove-Item htrace.txt -ErrorAction SilentlyContinue
            & $cdb -p $c.ProcessId -c ".logopen htrace.txt; !htrace; .logclose; qd" | Out-Null
            $me = "{0:x}" -f $c.ProcessId
            $e = New-Object System.Collections.Generic.List[object]
            $h = $null
            foreach ($l in [System.IO.File]::ReadLines((Join-Path (Get-Location).Path "htrace.txt"))) {
                if ($l -match "^Handle = 0x0*([0-9a-f]+) - (\w+)") { $h = $Matches[1]; $op = $Matches[2] }
                elseif ($h -and $l -match "^Thread ID = 0x0*([0-9a-f]+), Process ID = 0x0*([0-9a-f]+)") {
                    $e.Add([pscustomobject]@{ h = $h; op = $op; t = $Matches[1]; p = $Matches[2] }); $h = $null
                }
            }
            Write-Host "events: $($e.Count)"
            # The newest event comes first. The pipe whose two ends are in this process, and is not one of the first three.
            $names = @{}
            Select-String -Path pipes.txt -Pattern "handle +0x([0-9a-f]+) (server|client).*(cosmo\S+)" | ForEach-Object {
                $m = $_.Matches[0].Groups; $names[$m[3].Value] = @($names[$m[3].Value]) + @($m[1].Value) }
            foreach ($k in $names.Keys) {
                $two = @($names[$k] | Where-Object { $_ })
                if ($two.Count -lt 2 -or $k -match "-[012]$") { continue }
                Write-Host "pipe $k handles $two"
                $at = @($two | ForEach-Object { $x = $_; for ($q = 0; $q -lt $e.Count; $q++) { if ($e[$q].h -eq $x -and $e[$q].op -eq "OPEN") { $q; break } } })
                $lo = [Math]::Max(0, ($at | Measure-Object -Minimum).Minimum - 90)
                $hi = [Math]::Min($e.Count - 1, ($at | Measure-Object -Maximum).Maximum + 25)
                for ($q = $hi; $q -ge $lo; $q--) {
                    $w = if ($e[$q].p -eq $me) { "self" } else { "from process $($e[$q].p)" }
                    $x = if ($two -contains $e[$q].h) { "   <---" } else { "" }
                    Write-Host ("  {0,5} {1,-5} {2,4} thread {3} {4}{5}" -f $q, $e[$q].op, $e[$q].h, $e[$q].t, $w, $x)
                }
            }
        }
    }
    foreach ($c in $child) {
        Write-Host "== threads of $($c.ProcessId)"
        (Get-Process -Id $c.ProcessId).Threads | ForEach-Object { "{0} {1} {2} cpu {3}" -f $_.Id, $_.ThreadState, $_.WaitReason, $_.TotalProcessorTime.TotalMilliseconds }
    }
    Get-CimInstance Win32_Process | Where-Object { $_.CreationDate -ge $t -and $_.Name -in "beam.exe", "powershell.exe", "make.exe", "cc.exe", "sh.exe" } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    if (Test-Path $log) { Write-Host "== trace: $((Get-Item $log).Length) bytes"; Get-Content $log -Tail 700 }
    if ($hangs -ge 1) { break }
}
Write-Host "result: $hangs hangs in $([Math]::Min($n, $Count)) starts"
if ($hangs) { exit 1 }
