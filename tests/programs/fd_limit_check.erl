%% More than 1,024 open files (C78 of docs/UPSTREAM.md). The select()
%% back-end of ERTS had max_fds = FD_SETSIZE (1024). A socket above fd 1023
%% opened, but driver_select() failed, and the socket got no event.
%%
%%   beam.com tests/programs/fd_limit_check.erl
%%
%% 1. max_fds of check_io is the limit of open files (ulimit -n), also
%%    above 1024. On Windows, max_fds stays 1024.
%% 2. 1100 UDP sockets in the mode {active, true}: one datagram to the
%%    socket with the highest fd (above 1023) must arrive in 5 s, with no
%%    error report of driver_select().
%%
%% With a limit of 1200 open files or less, the check prints a line with
%% "skip" in place of "ok" (run.sh raises the soft limit to 4096 first).
%% The last line is "fd_limit_check: ok" or "fd_limit_check: skip".
-module(fd_limit_check).
-export([main/1]).

-define(SOCKETS, 1100).

main(_) ->
    Max = max_fds(),
    Limit = open_files(),
    case os:type() of
        {_, windows} ->
            io:format("fd_limit_check: max_fds ~b on Windows: ~s~n",
                      [Max, ok(Max =:= 1024)]),
            Max =:= 1024 orelse halt(1),
            io:format("fd_limit_check: ok~n");
        _ when Limit =/= unknown, Limit =< 1200 ->
            io:format("fd_limit_check: the limit of open files is ~b: skip~n", [Limit]),
            io:format("fd_limit_check: skip~n");
        _ ->
            io:format("fd_limit_check: max_fds ~b, the limit of open files ~p: ~s~n",
                      [Max, Limit, ok(Max > 1024 andalso (Limit =:= unknown orelse Max =:= Limit))]),
            Max > 1024 orelse halt(1),
            sockets(),
            io:format("fd_limit_check: ok~n")
    end,
    halt(0).

ok(true) -> "ok";
ok(false) -> "wrong".

%% The limit of fds of the poll set of the VM.
max_fds() ->
    Info = lists:flatten(erlang:system_info(check_io)),
    proplists:get_value(max_fds, Info, 0).

%% The soft limit of open files, from the shell of the system.
open_files() ->
    case string:to_integer(string:trim(os:cmd("ulimit -n"))) of
        {N, ""} -> N;
        _ -> unknown
    end.

sockets() ->
    logger:add_primary_filter(driver_select, {fun report/2, self()}),
    Socks = [begin
                 {ok, S} = gen_udp:open(0, [binary, {ip, {127, 0, 0, 1}}, {active, true}]),
                 S
             end || _ <- lists:seq(1, ?SOCKETS)],
    Fds = [{fd(S), S} || S <- Socks],
    {Top, Last} = lists:max(Fds),
    {ok, Port} = inet:port(Last),
    {ok, Out} = gen_udp:open(0, [binary, {ip, {127, 0, 0, 1}}]),
    ok = gen_udp:send(Out, {127, 0, 0, 1}, Port, <<"x">>),
    Got = receive
              {udp, Last, _, _, <<"x">>} -> true
          after 5000 -> false
          end,
    Reports = receive_reports([]),
    io:format("fd_limit_check: ~b sockets, a datagram to fd ~b: ~s~n",
              [?SOCKETS, Top, ok(Got andalso Top > 1023 andalso Reports =:= [])]),
    [io:format("fd_limit_check: report: ~ts~n", [R]) || R <- Reports],
    (Got andalso Top > 1023 andalso Reports =:= []) orelse halt(1),
    [gen_udp:close(S) || S <- [Out | Socks]],
    ok.

fd(S) ->
    {ok, Fd} = prim_inet:getfd(S),
    Fd.

%% A report of driver_select() goes to this process, as text.
report(#{msg := Msg} = Event, Pid) ->
    Text = case Msg of
               {string, S} -> unicode:characters_to_list(S);
               {report, R} -> io_lib:format("~p", [R]);
               {F, A} -> io_lib:format(F, A)
           end,
    case string:find(Text, "driver_select") of
        nomatch -> ignore;
        _ -> Pid ! {driver_select, lists:flatten(Text)}, Event
    end.

receive_reports(Acc) ->
    receive
        {driver_select, T} -> receive_reports([T | Acc])
    after 0 -> lists:reverse(Acc)
    end.
