%% The peer module of OTP with the file of the program: the program starts
%% its own file in erl mode as a new node, and controls it. The control
%% channel is the standard I/O of the node, then a TCP connection. The
%% node has no name, so no distribution and no epmd.
%%
%%   beam.com tests/programs/peer_check.erl -o peer_check.com
%%   ./peer_check.com
%%
%% For each channel, one line:
%%
%%   peer CHANNEL: release R, sum 6, own code true, error boom, bytes 1000000, sent 1000000
%%
%% Then the exit status of a port program, the output of os:cmd/1 (a
%% shell: on Windows, the sh of Git for Windows in PATH), and the bytes
%% that a port program gets when it reads its input only after 1 s (the
%% pipe stays full for that time):
%%
%%   exit status 3
%%   cmd hello
%%   slow reader 200000
%%
%% Then the bytes that a port program gets when the VM halts right after a
%% write of 65537 bytes, and the program reads only after 300 ms. On
%% Windows, the pipe holds 65536 bytes, and 1 byte waits in the pipe at the
%% halt (docs/UPSTREAM.md, C16):
%%
%%   halt reader 65537
%%
%% Then, on Windows only, a native port program that waits in large reads
%% (the free space of the write end of the pipe is then 0), and PowerShell,
%% which needs a console (docs/UPSTREAM.md, C102). Then, on each system, a
%% listen socket that a port program must not get, os:find_executable/1 (on
%% Windows, with the suffix .exe), a "#!" script as a port program, and a
%% port program with nouse_stdio (fds 3 and 4):
%%
%%   native reader true
%%   powershell ok
%%   closed listen socket refused
%%   find executable true
%%   script ok
%%   nouse_stdio fd ping
%%
%% Then the arguments that a port program gets, with quotes and
%% backslashes. On Windows, a process has one command line for all of them
%% (docs/UPSTREAM.md, C86):
%%
%%   arguments true
%%
%% On Windows, the spawn driver starts the port programs itself, with
%% posix_spawn() (docs/UPSTREAM.md, C16).
-module(peer_check).
-export([main/1]).

main(_) ->
    {ok, [[Exe]]} = init:get_argument(beam_com_exe),
    [check(Exe, Channel) || Channel <- [standard_io, tcp]],
    exit_status(Exe),
    io:format("cmd ~ts~n", [string:trim(os:cmd("echo hello"))]),
    slow_reader(200000),
    halt_reader(Exe),
    native_reader(),
    powershell(),
    closed_socket(Exe),
    find_executable(),
    script(Exe),
    nouse_stdio(Exe),
    arguments(Exe),
    ok.

%% The own file in erl mode as a port program: it evaluates CODE.
erl_port(Exe, Code, Options) ->
    open_port({spawn_executable, Exe},
              [binary, exit_status, {args, ["-noshell", "-eval", Code]},
               {env, [{"BEAM_COM_ERL", "1"}]} | Options]).

%% Wait for the end of PORT, with its output.
port_output(Port, Acc, What) ->
    receive
        {Port, {data, {eol, Data}}} -> port_output(Port, [Acc, Data, $\n], What);
        {Port, {data, Data}} -> port_output(Port, [Acc, Data], What);
        {Port, {exit_status, _}} -> iolist_to_binary(Acc)
    after 60000 ->
            io:format("~s: no end in 60 s~n", [What]),
            erlang:halt(1)
    end.

%% The own file in erl mode gives its arguments back.
arguments(Exe) ->
    Args = ["-DV=\\\"1.0\\\"", "a\\\"b c\\\"", "\\\\\"", "\"a\" b", "d\\d e\\", "caf\x{e9}", "", "end"],
    Code = "io:format(\"~w.~n\", [init:get_plain_arguments()]), halt().",
    Port = open_port({spawn_executable, Exe},
                     [binary, exit_status, {env, [{"BEAM_COM_ERL", "1"}]},
                      {args, ["-noshell", "-eval", Code, "-extra" | Args]}]),
    {ok, Tokens, _} = erl_scan:string(binary_to_list(port_output(Port, [], "arguments"))),
    {ok, Got} = erl_parse:parse_term(Tokens),
    io:format("arguments ~tp~n", [Got =:= Args orelse Got]).

%% On Windows: findstr.exe, a native program that waits in reads of 4 KiB
%% or more, so the free space of the write end of its pipe is 0. It gets
%% 20000 lines, and gives them back in order. It writes the last lines
%% only at the end of its input, so the check waits for 10000 lines.
native_reader() ->
    case os:type() of
        {unix, windows} ->
            Exe = os:find_executable("findstr"),
            Port = open_port({spawn_executable, Exe},
                             [binary, {line, 100}, {args, ["/B", "line"]}]),
            %% The program waits in its read.
            timer:sleep(500),
            port_command(Port, [io_lib:format("line ~6..0b~n", [I])
                                || I <- lists:seq(1, 20000)]),
            Ok = native_lines(Port, 1),
            %% The port is closed when the program stopped.
            try port_close(Port) catch error:badarg -> ok end,
            io:format("native reader ~p~n", [Ok]);
        _ ->
            ok
    end.

%% On Windows: PowerShell needs a console, but this process can have none, or
%% one with no window, for example in CI.
powershell() ->
    case os:type() of
        {unix, windows} ->
            Port = open_port({spawn_executable, os:find_executable("powershell")},
                             [binary, exit_status,
                              {args, ["-NoProfile", "-Command", "Write-Output ok; exit 3"]}]),
            io:format("powershell ~ts~n", [powershell(Port, <<>>)]);
        _ ->
            ok
    end.

powershell(Port, Acc) ->
    receive
        {Port, {data, Data}} -> powershell(Port, <<Acc/binary, Data/binary>>);
        {Port, {exit_status, 3}} -> string:trim(Acc);
        {Port, {exit_status, Status}} -> io_lib:format("~s, status ~b", [string:trim(Acc), Status])
    after 60000 -> "no end in 60 s"
    end.

native_lines(_Port, 10001) ->
    true;
native_lines(Port, I) ->
    Line = iolist_to_binary(io_lib:format("line ~6..0b", [I])),
    receive
        {Port, {data, {eol, Line}}} -> native_lines(Port, I + 1);
        {Port, {data, Other}} -> {line, I, Other}
    after 60000 ->
            {no_line_in_60_s, I}
    end.

%% A listen socket that closes after the start of a port program: a
%% connection must then fail, so the port program has no copy of it.
closed_socket(Exe) ->
    {ok, Listen} = gen_tcp:listen(0, [{ip, {127, 0, 0, 1}}]),
    {ok, PortNumber} = inet:port(Listen),
    Port = erl_port(Exe, "io:get_line(\"\"), halt().", []),
    ok = gen_tcp:close(Listen),
    Result = case gen_tcp:connect({127, 0, 0, 1}, PortNumber, [], 10000) of
                 {error, econnrefused} -> refused;
                 {ok, Socket} -> gen_tcp:close(Socket), accepted;
                 {error, Reason} -> Reason
             end,
    port_close(Port),
    io:format("closed listen socket ~p~n", [Result]).

%% On Windows, os:find_executable/1 tries the suffix .exe.
find_executable() ->
    Found = case os:type() of
                {unix, windows} ->
                    Path = os:find_executable("cmd"),
                    is_list(Path) andalso lists:suffix(".exe", string:lowercase(Path));
                _ ->
                    is_list(os:find_executable("sh"))
            end,
    io:format("find executable ~p~n", [Found]).

%% A "#!" script as a port program (on Windows, with the sh in PATH).
script(Exe) ->
    Path = filename:join(filename:dirname(Exe), "peer_check_script.sh"),
    ok = file:write_file(Path, "#!/bin/sh\necho script $1\n"),
    ok = file:change_mode(Path, 8#755),
    Port = open_port({spawn_executable, Path}, [binary, exit_status, {args, ["ok"]}]),
    Out = port_output(Port, [], "script"),
    ok = file:delete(Path),
    io:format("~ts~n", [string:trim(Out)]).

%% A port program with nouse_stdio: its input is fd 3, its output fd 4.
nouse_stdio(Exe) ->
    Code = "P = open_port({fd, 3, 4}, [binary]),"
        " receive {P, {data, D}} -> port_command(P, [<<\"fd \">>, D]) end,"
        " halt().",
    Port = erl_port(Exe, Code, [nouse_stdio]),
    port_command(Port, <<"ping">>),
    Out = port_output(Port, [], "nouse_stdio"),
    io:format("nouse_stdio ~ts~n", [Out]).

%% A port program that reads its input after 1 s, and counts N bytes.
slow_reader(N) ->
    %% dd with bs=1 reads exactly N bytes on each system (head -c is not
    %% on each BSD). ERTS puts "exec " before the command, so the list of
    %% commands goes to a new sh.
    Port = open_port({spawn, "sh -c 'sleep 1; dd bs=1 count=" ++ integer_to_list(N)
                      ++ " 2>/dev/null | wc -c'"},
                     [binary, exit_status, use_stdio]),
    port_command(Port, binary:copy(<<"z">>, N)),
    Count = slow_output(Port, <<>>),
    io:format("slow reader ~ts~n", [string:trim(Count)]).

slow_output(Port, Acc) ->
    receive
        {Port, {data, Data}} -> slow_output(Port, <<Acc/binary, Data/binary>>);
        {Port, {exit_status, _}} -> Acc
    after 60000 ->
            io:format("slow reader: no end in 60 s~n"),
            erlang:halt(1)
    end.

%% A node that writes 65537 bytes to a port program and halts at once. The
%% program reads its input after 300 ms, and writes the number of bytes to
%% a file.
%%
%% The program first makes a ready file (a built-in command of sh), and
%% the node writes and halts only after the file exists. On Windows, the
%% halt waits at most 2 s for the byte in the pipe, and the start of sh
%% alone can take more time on a slow computer: CI on Windows arm64 once
%% got 4096.
%%
%% The sh of FreeBSD and NetBSD runs the last command in its own process.
%% The ":" at the end keeps wc out of this process: the ">" of wc would
%% close the output of the port program before wc reads its input, and a
%% port closes, with the bytes that wait, when its program closes its
%% output.
halt_reader(Exe) ->
    Dir = filename:dirname(Exe),
    File = filename:join(Dir, "peer_check_halt.txt"),
    Ready = filename:join(Dir, "peer_check_ready.txt"),
    _ = file:delete(File),
    _ = file:delete(Ready),
    Code = lists:flatten(
             io_lib:format("P = open_port({spawn, \"sh -c ': > peer_check_ready.txt; sleep 0.3;"
                           " wc -c > peer_check_halt.txt; :'\"}, [binary, use_stdio, {cd, ~p}]),"
                           " W = fun W(0) -> ok; W(N) -> case filelib:is_regular(~p) of"
                           " true -> ok; false -> timer:sleep(10), W(N - 1) end end,"
                           " W(6000),"
                           " port_command(P, binary:copy(<<\"h\">>, 65537)), halt().",
                           [Dir, Ready])),
    Port = erl_port(Exe, Code, []),
    _ = port_output(Port, [], "halt reader"),
    Count = halt_count(File, erlang:monotonic_time(millisecond) + 60000),
    _ = file:delete(File),
    _ = file:delete(Ready),
    io:format("halt reader ~ts~n", [Count]).

%% The content of FILE when it has a complete line, or a text at the end
%% of the time.
halt_count(File, End) ->
    case file:read_file(File) of
        {ok, <<_, _/binary>> = Data} when binary_part(Data, byte_size(Data), -1) =:= <<"\n">> ->
            string:trim(Data);
        _ ->
            case erlang:monotonic_time(millisecond) > End of
                true ->
                    <<"no count in 60 s">>;
                false ->
                    timer:sleep(10),
                    halt_count(File, End)
            end
    end.

%% The own file in erl mode, which stops with the status 3.
exit_status(Exe) ->
    Port = open_port({spawn_executable, Exe},
                     [exit_status, {args, ["-noshell", "-eval", "erlang:halt(3)."]},
                      {env, [{"BEAM_COM_ERL", "1"}]}]),
    receive
        {Port, {exit_status, Status}} -> io:format("exit status ~b~n", [Status])
    after 60000 ->
            io:format("exit status: no status in 60 s~n"),
            erlang:halt(1)
    end.

check(Exe, Channel) ->
    %% A node with a TCP channel stays a child of this program (detached
    %% false): erl mode has no erlexec, which would detach it.
    Options = case Channel of
                  standard_io -> #{connection => standard_io};
                  tcp -> #{connection => 0, detached => false}
              end,
    {ok, Peer, _Node} = peer:start_link(Options#{exec => {Exe, []},
                                                 env => [{"BEAM_COM_ERL", "1"}],
                                                 wait_boot => 60000}),
    Release = peer:call(Peer, erlang, system_info, [otp_release]),
    Release = erlang:system_info(otp_release),
    Sum = peer:call(Peer, lists, sum, [[1, 2, 3]]),
    %% erl mode has the applications of the zip in the code path.
    Own = peer:call(Peer, code, which, [?MODULE]) =/= non_existing,
    %% An error in the node comes back as the same error.
    Error = try peer:call(Peer, erlang, error, [boom]) catch error:E -> E end,
    %% A large reply goes through the channel in many parts.
    Bytes = byte_size(peer:call(Peer, binary, copy, [<<"x">>, 1000000], 60000)),
    %% A large request goes to the node in many parts (on Windows, more
    %% than the 4 KiB of the buffer of a pipe).
    Sent = peer:call(Peer, erlang, byte_size, [binary:copy(<<"y">>, 1000000)], 60000),
    ok = peer:stop(Peer),
    io:format("peer ~s: release ~s, sum ~b, own code ~p, error ~p, bytes ~b, sent ~b~n",
              [Channel, Release, Sum, Own, Error, Bytes, Sent]).
