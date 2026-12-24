%% A message that init does not know, while init:stop/0 stops the system:
%%
%%   beam.com tests/programs/stop_check.erl
%%
%% init writes such a message to the log. A filter of the log needs a
%% module that is not loaded, and the code server has already stopped.
%% init then waited for its own reply, and the VM never ended
%% (patches/otp/0012-init-stop-in-boot.patch). The Logger of Elixir has
%% such filters, and an application that calls System.stop/0 in its start
%% gives init such a message.
%%
%% The program starts its own file in erl mode, and that VM must end in
%% 60 s. The last line is "stop_check: ok".
-module(stop_check).
-export([main/1]).

%% The process of the message is not a process of an application, so it
%% lives until init kills all processes. It holds application_controller:
%% init then waits for the end of that process when the message comes.
-define(CODE,
        "ok = logger:set_primary_config(level, all),"
        "Filter = fun(Event, _) -> io_lib_pretty:print(Event), Event end,"
        "ok = logger:add_primary_filter(stop_check, {Filter, []}),"
        "Main = self(),"
        "spawn(fun() ->"
        "    group_leader(whereis(init), self()),"
        "    process_flag(trap_exit, true),"
        "    process_flag(priority, high),"
        "    Controller = whereis(application_controller),"
        "    Ref = monitor(process, code_server),"
        "    Main ! ready,"
        "    receive {'DOWN', Ref, _, _, _} -> ok end,"
        "    erlang:suspend_process(Controller),"
        "    init ! {stop_check, [self()]},"
        "    receive after 200 -> ok end,"
        "    erlang:resume_process(Controller)"
        "end),"
        "receive ready -> ok end,"
        "false = code:is_loaded(io_lib_pretty),"
        "erlang:display(stop),"
        "init:stop().").

main(_) ->
    {ok, [[Exe]]} = init:get_argument(beam_com_exe),
    Port = open_port({spawn_executable, Exe},
                     [binary, exit_status, stderr_to_stdout,
                      {args, ["-noshell", "-eval", ?CODE]},
                      {env, [{"BEAM_COM_ERL", "1"}]}]),
    output(Port).

output(Port) ->
    receive
        {Port, {data, Data}} ->
            io:put_chars(Data),
            output(Port);
        {Port, {exit_status, 0}} ->
            io:format("stop_check: ok~n");
        {Port, {exit_status, Status}} ->
            io:format("stop_check: exit status ~b~n", [Status]),
            erlang:halt(1)
    after 60000 ->
            %% The end of the standard input does not stop that VM.
            {os_pid, Pid} = erlang:port_info(Port, os_pid),
            io:format("stop_check: the VM ~b does not end~n", [Pid]),
            erlang:halt(1)
    end.
