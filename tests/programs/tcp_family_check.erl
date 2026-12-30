%% A one-file program for "beam.com INPUT -o app.com" that tests gen_tcp
%% and httpc with the address families in the WebAssembly runtime
%% (tests/host/boot_app_com.mjs). The options inet and inet6 must give the
%% sockets of the host (wasm_tcp), as with no family: the VM has no sockets
%% of its own, and inet_tcp gives eafnosupport
%% (patches/otp/0013-tcp-module-family.patch).
%%
%% Port CHECK_PORT of this computer (default 18099) has an HTTP server that
%% gives 200 with the body "hello". The last line is "tcp_family_check: ok".
%% An app.com with "-a ssl": httpc needs that application.
-module(tcp_family_check).
-export([main/1]).

main(_) ->
    Port = list_to_integer(os:getenv("CHECK_PORT", "18099")),
    IP = {127, 0, 0, 1},
    V6 = {0, 0, 0, 0, 0, 0, 0, 1},
    wasm_tcp = inet_db:tcp_module(),
    Checks =
        [{text("connect", To, Opts), fun() -> page(gen_tcp:connect(To, Port, [binary, {active, false} | Opts])) end}
         || {To, Opts} <- [{IP, []}, {IP, [inet]}, {"localhost", [inet]}, {"localhost", [inet6]}]] ++
        %% An address of the socket module.
        [{text("connect sockaddr", Addr, []),
          fun() ->
              page(gen_tcp:connect(#{family => inet, addr => Addr, port => Port}, [binary, {active, false}]))
          end}
         || Addr <- [IP, loopback]] ++
        [{text("listen", P, Opts), fun() -> {ok, _} = gen_tcp:listen(P, Opts), ok end}
         || {P, Opts} <- [{4001, [inet]}, {4002, [inet6]}, {4003, [inet6, {ip, V6}]}]] ++
        [{"httpc " ++ Host, fun() -> http("http://" ++ Host ++ ":" ++ integer_to_list(Port) ++ "/") end}
         || Host <- ["127.0.0.1", "localhost"]],
    {ok, _} = application:ensure_all_started(inets),
    case [Name || {Name, F} <- Checks, not check(Name, F)] of
        [] -> io:format("tcp_family_check: ok~n");
        Bad -> io:format("tcp_family_check: FAIL: ~p~n", [Bad])
    end.

check(Name, F) ->
    try F() of
        ok -> io:format("~ts: ok~n", [Name]), true
    catch
        _:Reason -> io:format("~ts: ~0p~n", [Name, Reason]), false
    end.

text(What, To, Opts) -> lists:flatten(io_lib:format("~s ~0p ~0p", [What, To, Opts])).

%% A request on a socket of the host.
page({ok, {'$inet', wasm_tcp, _} = S}) ->
    ok = gen_tcp:send(S, "GET / HTTP/1.0\r\nhost: localhost\r\n\r\n"),
    <<"HTTP/1.1 200", _/binary>> = Text = all(S, <<>>),
    <<"hello">> = binary:part(Text, byte_size(Text), -5),
    ok = gen_tcp:close(S).

all(S, Acc) ->
    case gen_tcp:recv(S, 0, 5000) of
        {ok, Data} -> all(S, <<Acc/binary, Data/binary>>);
        {error, closed} -> Acc
    end.

%% The runtime has no root certificates (beam.com --cacerts), and httpc
%% reads them for each request, unless the request has the option ssl.
http(Url) ->
    {ok, {{_, 200, _}, _, "hello"}} =
        httpc:request(get, {Url, []}, [{timeout, 5000}, {ssl, [{verify, verify_none}]}], []),
    ok.
