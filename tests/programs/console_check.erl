%% The compiler and make of beam.com when beam.com is the first program of a
%% console, as after a double click or in a new tab of Windows Terminal, and
%% when it uses the console of another program (docs/UPSTREAM.md, C102 and
%% C103). cc and make start with execve(), so on Windows the new process has
%% this program as its parent. It stopped before its first instruction, or
%% it gave no status. In a recipe with a shell, make gives sh no console.
%%   BEAM_COM_ERL=1 beam.com -noshell -pa DIR -s console_check
%% DIR has console_check.beam. A second beam.com in a new console does the
%% same steps, and writes the result to a file.
-module(console_check).
-export([start/0, first/1]).

start() ->
    Dir = filename:join(tmp(), "console_check." ++ os:getpid()),
    ok = file:make_dir(Dir),
    Status =
        try
            report("the console of another program", steps(Dir)),
            File = filename:join(Dir, "result"),
            ok = new_console(Dir, File),
            {ok, [Steps]} = file:consult(File),
            report("a new console", Steps),
            io:format("console_check: ok~n"),
            0
        catch
            Class:Reason:Stack ->
                io:format("console_check: ~p~n", [{Class, Reason, Stack}]),
                1
        after
            ok = file:del_dir_r(Dir)
        end,
    halt(Status).

%% The second beam.com. Its work directory is the directory of the check.
first([File]) ->
    timer:sleep(5000),
    {ok, Dir} = file:get_cwd(),
    ok = file:write_file(atom_to_list(File), io_lib:format("~p.~n", [steps(Dir)])),
    halt().

report(Where, Steps) ->
    [{cc, 0, <<>>}, {sh, 0, <<"made">>}, {make, 0, <<"made">>}] = Steps,
    io:format("console_check: ~s: ok~n", [Where]).

steps(Dir) ->
    ok = file:write_file(filename:join(Dir, "t.c"), "int f(int a) { return a + 1; }\n"),
    Recipe = "cc -c -o t.o t.c && echo made",
    ok = file:write_file(filename:join(Dir, "Makefile"), ["all:\n\t", Recipe, "\n"]),
    %% CI sets BEAM_COM_VERBOSE, and beam.com then writes more lines.
    Quiet = {"BEAM_COM_VERBOSE", false},
    {0, Out} = run(Dir, "/zip/bin/cc_links", [], [Quiet]),
    Links = lists:last(string:lexemes(binary_to_list(Out), "\r\n")),
    Env = [Quiet, {"BEAM_COM_CC_ARCH", "x86_64"},
           {"PATH", Links ++ ":" ++ os:getenv("PATH")}],
    %% beam.com brings its sh only on Windows.
    Sh = case os:type() of
             {unix, windows} -> filename:join(Links, "sh");
             _ -> "/bin/sh"
         end,
    [begin
         {Status, Text} = run(Dir, Program, Args, Env),
         {Name, Status, string:trim(Text)}
     end || {Name, Program, Args} <-
                [{cc, filename:join(Links, "cc"), ["-c", "-o", "t.o", "t.c"]},
                 {sh, Sh, ["-c", Recipe]},
                 {make, filename:join(Links, "make"), ["-s", "SHELL=" ++ Sh]}]].

%% Start-Process of PowerShell gives the program a new console.
new_console(Dir, File) ->
    {ok, [[Exe]]} = init:get_argument(beam_com_exe),
    Args = ["-noshell", "-pa", filename:absname(filename:dirname(code:which(?MODULE))),
            "-s", "console_check", "first", File],
    {0, <<>>} =
        case os:type() of
            {unix, windows} ->
                Quoted = lists:join(",", [["'", A, "'"] || A <- Args]),
                Command = ["$ErrorActionPreference = 'Stop'; "
                           "$p = Start-Process -PassThru -WindowStyle Hidden -FilePath '",
                           windows(Exe), "' -ArgumentList ", Quoted, "; "
                           "& 'C:\\Program Files (x86)\\Windows Kits\\10\\Debuggers\\x64\\cdb.exe' -p $p.Id -c '!htrace -enable; qd' | Out-Null; "
                           "if (!$p.WaitForExit(120000)) { $p.Kill(); 'no end in 120 s' }"],
                run(Dir, os:find_executable("powershell"),
                    ["-NoProfile", "-Command", lists:flatten(Command)],
                    case os:getenv("CONSOLE_TRACE") of
                        false -> [];
                        Log -> [{"STRACE", "1"}, {"KPRINTF_LOG", Log}]
                    end);
            _ ->
                run(Dir, Exe, Args, [])
        end,
    ok.

%% /C/dir/file: C:\dir\file
windows([$/, Drive, $/ | Path]) ->
    [Drive, $:, $\\ | [case C of $/ -> $\\; _ -> C end || C <- Path]].

run(Dir, Program, Args, Env) ->
    note("start ~s ~p", [Program, Args]),
    Port = open_port({spawn_executable, Program},
                     [{args, Args}, {cd, Dir}, {env, Env}, exit_status, stderr_to_stdout, binary]),
    note("port ~p ~p", [Port, erlang:port_info(Port)]),
    R = output(Port, <<>>),
    note("result ~p", [R]),
    R.

output(Port, Acc) ->
    receive
        {Port, {data, Data}} ->
            note("data ~p", [Data]),
            output(Port, <<Acc/binary, Data/binary>>);
        {Port, {exit_status, Status}} -> {Status, Acc}
    after 20000 ->
        note("LATE ~p ~p ~p", [Port, erlang:port_info(Port), process_info(self(), messages)]),
        [note("a port: ~p ~p", [P, erlang:port_info(P)]) || P <- erlang:ports()],
        %% Another program: does its end wake the first port?
        P2 = open_port({spawn_executable, os:find_executable("whoami")}, [exit_status, stderr_to_stdout, binary]),
        receive {P2, {exit_status, S2}} -> note("other program: status ~p", [S2])
        after 5000 -> note("other program: LATE ~p", [erlang:port_info(P2)])
        end,
        receive
            {Port, {exit_status, S1}} -> note("now the first port: ~p", [S1]), {S1, Acc}
        after 3000 ->
            note("the first port stays late ~p ~p", [erlang:port_info(Port), process_info(self(), messages)]),
            timer:sleep(infinity)
        end
    end.

note(F, A) ->
    {_, _, U} = os:timestamp(),
    {_, {H, M, S}} = calendar:local_time(),
    file:write_file(filename:join(tmp(), "console_notes." ++ os:getpid()),
                    io_lib:format("~2..0b:~2..0b:~2..0b.~6..0b " ++ F ++ "~n", [H, M, S, U | A]), [append]).

tmp() ->
    case [D || V <- ["TMPDIR", "TEMP"], D <- [os:getenv(V)], D =/= false, D =/= ""] of
        [D | _] -> D;
        [] -> "/tmp"
    end.
