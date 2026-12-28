%% The socket NIF (issue 246): the module socket, and gen_tcp and gen_udp
%% with {inet_backend, socket}. Before, the build had no socket NIF
%% (--disable-esock), and socket:open/3 gave {error, {invalid, {protocol,
%% tcp}}}.
%%
%%   beam.com tests/programs/socket_check.erl
%%
%% Cosmopolitan gives many socket constants only at run time, with other
%% values on each system. Each option check sets a value and reads it
%% back, so a wrong constant shows.
%%
%% Each line ends with "ok", and the last line is "socket_check: ok".
-module(socket_check).
-export([main/1]).

%% The loopback address of IPv4, with a port (0: any free port).
loop(Port) -> #{family => inet, addr => {127, 0, 0, 1}, port => Port}.


main(_) ->
    %% socket:is_supported(socket) is false also on plain OTP: socket is
    %% not a key of socket:supports/0. An open shows the NIF.
    {ok, S} = socket:open(inet, stream, tcp),
    check("open and close", socket:close(S) =:= ok),
    tcp(),
    nowait(),
    udp(),
    udp_empty(),
    msg(),
    options(),
    gen_tcp_socket(),
    gen_udp_socket(),
    io:format("socket_check: ok~n"),
    halt(0).

check(What, true) ->
    io:format("socket_check: ~s: ok~n", [What]);
check(What, Other) ->
    io:format("socket_check: ~s: ~p~n", [What, Other]),
    halt(1).

%% A stream socket: listen, connect, accept, send and recv.
tcp() ->
    {ok, L} = socket:open(inet, stream, tcp),
    ok = socket:bind(L, loop(0)),
    ok = socket:listen(L),
    {ok, #{port := Port}} = socket:sockname(L),
    {ok, C} = socket:open(inet, stream, tcp),
    ok = socket:connect(C, loop(Port), 5000),
    {ok, A} = socket:accept(L, 5000),
    ok = socket:send(C, <<"ping">>, 5000),
    {ok, Got} = socket:recv(A, 4, 5000),
    ok = socket:send(A, <<"pong">>, 5000),
    {ok, Back} = socket:recv(C, 4, 5000),
    {ok, #{port := Peer}} = socket:peername(A),
    {ok, #{port := Mine}} = socket:sockname(C),
    [socket:close(S) || S <- [A, C, L]],
    check("tcp: connect, send and recv", {Got, Back, Peer} =:= {<<"ping">>, <<"pong">>, Mine}).

%% An accept with nowait: the NIF gives a select handle, and the poll set
%% of ERTS (enif_select) sends the message when a client connects.
nowait() ->
    {ok, L} = socket:open(inet, stream, tcp),
    ok = socket:bind(L, loop(0)),
    ok = socket:listen(L),
    {ok, #{port := Port}} = socket:sockname(L),
    {select, {select_info, _, Handle}} = socket:accept(L, nowait),
    {ok, C} = socket:open(inet, stream, tcp),
    ok = socket:connect(C, loop(Port), 5000),
    Ready = receive
                {'$socket', L, select, Handle} -> true
            after 5000 -> false
            end,
    {ok, A} = socket:accept(L, 5000),
    {select, {select_info, _, H2}} = socket:recv(A, 0, nowait),
    ok = socket:send(C, <<"x">>, 5000),
    Data = receive
               {'$socket', A, select, H2} -> socket:recv(A, 0, 0)
           after 5000 -> no_select
           end,
    [socket:close(S) || S <- [A, C, L]],
    check("nowait: the select messages of accept and recv", {Ready, Data} =:= {true, {ok, <<"x">>}}).

%% A datagram socket: sendto and recvfrom.
udp() ->
    {ok, R} = socket:open(inet, dgram, udp),
    ok = socket:bind(R, loop(0)),
    {ok, To} = socket:sockname(R),
    {ok, S} = socket:open(inet, dgram, udp),
    ok = socket:bind(S, loop(0)),
    {ok, #{port := From}} = socket:sockname(S),
    ok = socket:sendto(S, <<"datagram">>, To, 5000),
    {ok, {#{port := Src}, Data}} = socket:recvfrom(R, 0, 5000),
    [socket:close(X) || X <- [R, S]],
    check("udp: sendto and recvfrom", {Src, Data} =:= {From, <<"datagram">>}).

%% sendmsg and recvmsg. With {ip, recvttl}, recvmsg gives the TTL of the
%% datagram in a control message. The struct cmsghdr of Cosmopolitan has
%% the Linux layout, and the NIF converts the control messages of the
%% BSDs and macOS (C79). On Windows, the libc has no control messages,
%% and recvmsg gives none.
msg() ->
    {ok, R} = socket:open(inet, dgram, udp),
    ok = socket:bind(R, loop(0)),
    {ok, To} = socket:sockname(R),
    Ttl = socket:setopt(R, {ip, recvttl}, true),
    {ok, S} = socket:open(inet, dgram, udp),
    ok = socket:bind(S, loop(0)),
    {ok, #{port := From}} = socket:sockname(S),
    ok = socket:sendmsg(S, #{addr => To, iov => [<<"msg">>]}, 5000),
    {ok, #{addr := #{port := Src}, iov := Iov, ctrl := Ctrl}} =
        socket:recvmsg(R, 0, 0, 5000),
    check("msg: sendmsg and recvmsg",
          {Src, iolist_to_binary(Iov)} =:= {From, <<"msg">>}),
    Control = case os:type() of
                  {_, windows} -> Ctrl =:= [];
                  _ -> Ttl =:= ok andalso ttl(Ctrl)
              end,
    check("msg: the control message of recvttl", Control),
    %% A control message in sendmsg: some systems refuse IP_TOS there.
    Tos = [#{level => ip, type => tos, value => 16#10}],
    Sent = socket:sendmsg(S, #{addr => To, iov => [<<"tos">>], ctrl => Tos}, 5000),
    Got = case Sent of
              ok ->
                  {ok, #{iov := Iov2}} = socket:recvmsg(R, 0, 0, 5000),
                  iolist_to_binary(Iov2);
              {error, _} ->
                  none
          end,
    [socket:close(X) || X <- [R, S]],
    What = io_lib:format("msg: sendmsg with a control message, ~0p", [Sent]),
    check(What, Got =:= <<"tos">> orelse Got =:= none).

%% One control message of the level ip with the TTL 64: as a value, or as
%% the first byte of the data (an unsigned char on the BSDs).
ttl([#{level := ip} = C]) ->
    maps:get(value, C, none) =:= 64 orelse
        binary:first(maps:get(data, C, <<0>>)) =:= 64;
ttl(Other) ->
    Other.

%% Each option: set a value, and read it back.
options() ->
    {ok, S} = socket:open(inet, stream, tcp),
    Sets = [{{socket, reuseaddr}, true},
            {{socket, keepalive}, true},
            {{socket, rcvbuf}, 65536},
            {{socket, sndbuf}, 65536},
            {{socket, linger}, #{onoff => true, linger => 3}},
            {{ip, ttl}, 33},
            {{ip, tos}, 16},
            {{tcp, nodelay}, true}],
    Results = [{Opt, set_get(S, Opt, Value)} || {Opt, Value} <- Sets],
    %% {socket, protocol} and {socket, domain} need SO_PROTOCOL and
    %% SO_DOMAIN, which Cosmopolitan does not define (macOS has neither).
    Type = socket:getopt(S, {socket, type}),
    socket:close(S),
    Bad = [R || {_, Result} = R <- Results, Result =/= ok],
    check("options: each value reads back", Bad =:= [] orelse Bad),
    check("options: type", Type =:= {ok, stream}).

set_get(S, Opt, Value) ->
    case socket:setopt(S, Opt, Value) of
        ok ->
            case socket:getopt(S, Opt) of
                {ok, Value} -> ok;
                %% {ip, tos} reads back as a map with the native value.
                {ok, #{native := Value}} -> ok;
                %% The kernel can change a buffer size (Linux doubles it).
                {ok, N} when is_integer(N), is_integer(Value), N >= Value -> ok;
                Other -> {get, Other}
            end;
        Error -> {set, Error}
    end.

%% gen_tcp on the socket back end.
gen_tcp_socket() ->
    Opts = [{inet_backend, socket}, binary, {active, false}, {ip, {127, 0, 0, 1}}],
    {ok, L} = gen_tcp:listen(0, Opts),
    {ok, Port} = inet:port(L),
    {ok, C} = gen_tcp:connect({127, 0, 0, 1}, Port, [{inet_backend, socket}, binary, {active, false}], 5000),
    {ok, A} = gen_tcp:accept(L, 5000),
    ok = gen_tcp:send(C, <<"hello">>),
    {ok, Got} = gen_tcp:recv(A, 5, 5000),
    ok = inet:setopts(A, [{active, once}]),
    ok = gen_tcp:send(C, <<"again">>),
    Active = receive
                 {tcp, A, Data} -> Data
             after 5000 -> none
             end,
    [gen_tcp:close(S) || S <- [A, C, L]],
    check("gen_tcp with inet_backend socket", {Got, Active} =:= {<<"hello">>, <<"again">>}).

%% An empty datagram (C110 of docs/UPSTREAM.md): it arrives, with the
%% address of its sender, before the next one. gen_udp uses the driver
%% inet_drv here.
udp_empty() ->
    {ok, R} = gen_udp:open(0, [binary, {active, false}, {ip, {127, 0, 0, 1}}]),
    {ok, Port} = inet:port(R),
    {ok, G} = gen_udp:open(0, [binary, {ip, {127, 0, 0, 1}}]),
    {ok, S} = socket:open(inet, dgram, udp),
    ok = socket:bind(S, loop(0)),
    {ok, #{port := From}} = socket:sockname(S),
    {ok, Gen} = inet:port(G),
    Sent = [gen_udp:send(G, {127, 0, 0, 1}, Port, <<>>),
            gen_udp:send(G, {127, 0, 0, 1}, Port, <<"a">>),
            socket:sendto(S, <<>>, loop(Port), 5000),
            socket:sendto(S, <<"b">>, loop(Port), 5000)],
    Got = [gen_udp:recv(R, 0, 5000) || ok <- Sent],
    [gen_udp:close(X) || X <- [R, G]],
    socket:close(S),
    Ip = {127, 0, 0, 1},
    check("udp: empty datagrams",
          {Sent, Got} =:= {[ok, ok, ok, ok],
                           [{ok, {Ip, Gen, <<>>}}, {ok, {Ip, Gen, <<"a">>}},
                            {ok, {Ip, From, <<>>}}, {ok, {Ip, From, <<"b">>}}]}
          orelse {Sent, Got}).

%% gen_udp on the socket back end.
gen_udp_socket() ->
    {ok, R} = gen_udp:open(0, [{inet_backend, socket}, binary, {active, false}, {ip, {127, 0, 0, 1}}]),
    {ok, Port} = inet:port(R),
    {ok, S} = gen_udp:open(0, [{inet_backend, socket}, binary, {ip, {127, 0, 0, 1}}]),
    ok = gen_udp:send(S, {127, 0, 0, 1}, Port, <<"udp">>),
    Got = gen_udp:recv(R, 0, 5000),
    [gen_udp:close(X) || X <- [R, S]],
    check("gen_udp with inet_backend socket", element(1, Got) =:= ok andalso element(3, element(2, Got)) =:= <<"udp">>).
