%% A precompiled NIF library from Hex (docs/NIFS.md, "Precompiled NIF
%% libraries"): the library of rusty_csv 0.5.0 for the CPU, as
%% rustler_precompiled gets it. ABI musl or gnu: the shared object of
%% Linux, which beam.com loads with c_src/cosmo/beam_com_nif_so.c on
%% x86_64 on each system, and on aarch64 on Linux and Windows. ABI darwin: the dylib of
%% macOS for the CPU, which beam.com loads with
%% c_src/cosmo/beam_com_nif_macho.c on macOS.
%%
%%   beam.com tests/programs/so_check.erl -- musl|gnu|darwin DIR
%%
%% When DIR has no librustycsv.so, the program gets the file of the
%% release of rusty_csv and checks its SHA-256 (the checksum file of the
%% package on Hex). Then it makes the module Elixir.RustyCSV.Native with
%% the 24 functions of the NIF, as the Elixir code of the package does,
%% and calls them: a parse, a parallel parse (the threads of Rust), the
%% streaming parser (a resource), 50 processes at a time, and a bad
%% argument.
%%
%% Each line ends with "ok" (or "skip" on a system that cannot run the
%% library), and the last line is "so_check: ok".
-module(so_check).
-export([main/1]).

-define(BASE, "https://github.com/jeffhuen/rustycsv/releases/download/v0.5.0/").
-define(TARBALL(Target), "librustycsv-v0.5.0-nif-2.18-" ++ Target ++ ".so.tar.gz").

%% The checksums of checksum-Elixir.RustyCSV.Native.exs of rusty_csv 0.5.0.
sha256("x86_64", "musl") -> "826dd3c912d0e8ee6b421f06a1692c0468a9a9cc29cdd33588dcf2f220b29976";
sha256("x86_64", "gnu") -> "cea5cb5052c0fc25d4495e505557f04f2ccb19a949bab84396152678a0bc6c11";
sha256("aarch64", "musl") -> "63182a3e47fcb91e4759a9cdbdd226bb479f20d3bf48ee9a5f834f4737967bf5";
sha256("aarch64", "gnu") -> "e53a8b77393deff0da782cd4d587bb647f39fb50ed655b5fbdc7695ebad7113b";
sha256("aarch64", "darwin") -> "3bef22a5b1f4403ff88e0de489aebe15dc4c9c9e491e36c1faa7b6a53f306f30";
sha256("x86_64", "darwin") -> "1fcbd3da0a5a8a9017a43773b0a4367848467dccd1028ffe1685d485ba48b9c6".

%% The target of the release of rusty_csv.
target(Cpu, "darwin") -> Cpu ++ "-apple-darwin";
target(Cpu, Abi) -> Cpu ++ "-unknown-linux-" ++ Abi.

%% The NIF functions of RustyCSV.Native 0.5.0.
funcs() ->
    [{encode_string_parallel, 7}, {encode_string, 7}, {parse_to_maps_parallel, 7},
     {parse_to_maps, 8}, {parse_string_zero_copy_with_config, 5}, {parse_string_zero_copy, 1},
     {parse_string_parallel_with_config, 5}, {parse_string_parallel, 1},
     {streaming_set_max_buffer, 2}, {streaming_status, 1}, {streaming_finalize, 1},
     {streaming_next_rows, 2}, {get_rust_memory_peak, 0}, {streaming_feed, 2},
     {streaming_new_with_config, 4}, {streaming_new, 0}, {parse_string_indexed_with_config, 5},
     {parse_string_indexed, 1}, {parse_string_fast_with_config, 5}, {parse_string_fast, 1},
     {parse_string_with_config, 5}, {parse_string, 1}, {reset_rust_memory_stats, 0},
     {get_rust_memory, 0}].

main([Abi, Dir]) when Abi =:= "musl"; Abi =:= "gnu" ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"x86_64" ++ _, _} ->
            run("x86_64", Abi, Dir);
        {"aarch64" ++ _, {unix, Os}} when Os =:= linux; Os =:= windows ->
            run("aarch64", Abi, Dir);
        _ ->
            skip(Abi, "the code of aarch64 for Linux runs only on Linux and Windows")
    end;
main(["darwin", Dir]) ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"aarch64" ++ _, {unix, darwin}} ->
            run("aarch64", "darwin", Dir);
        {"x86_64" ++ _, {unix, darwin}} ->
            run("x86_64", "darwin", Dir);
        _ ->
            skip("darwin", "the dylib of macOS runs only on macOS")
    end.

skip(Abi, Why) ->
    io:format("so_check: ~s: ~s: skip~n", [Abi, Why]),
    io:format("so_check: ok~n").

run(Cpu, Abi, Dir) ->
    Lib = filename:join(Dir, "librustycsv.so"),
    case filelib:is_regular(Lib) of
        true -> ok;
        false -> fetch(Cpu, Abi, Lib)
    end,
    M = 'Elixir.RustyCSV.Native',
    T0 = erlang:monotonic_time(millisecond),
    {module, M} = code:load_binary(M, "rustycsv.erl", module(filename:rootname(Lib))),
    check("compile and load in ~b ms", [erlang:monotonic_time(millisecond) - T0], true),
    Small = M:parse_string(<<"a,b\n1,2\n\"x,y\",z\n">>),
    check("parse_string", [], Small =:= [[<<"a">>, <<"b">>], [<<"1">>, <<"2">>], [<<"x,y">>, <<"z">>]]),
    Big = iolist_to_binary([["r", integer_to_list(I), ",", integer_to_list(I * 2), "\n"]
                            || I <- lists:seq(1, 200000)]),
    P = M:parse_string_parallel(Big),
    check("parse_string_parallel, ~b rows", [length(P)],
          length(P) =:= 200000 andalso lists:last(P) =:= [<<"r200000">>, <<"400000">>]),
    S = M:streaming_new(),
    _ = M:streaming_feed(S, <<"h1,h2\nq,">>),
    _ = M:streaming_feed(S, <<"w\ne,r\n">>),
    Rows = M:streaming_next_rows(S, 10),
    _ = M:streaming_finalize(S),
    check("the streaming parser", [], Rows =:= [[<<"h1">>, <<"h2">>], [<<"q">>, <<"w">>], [<<"e">>, <<"r">>]]),
    Self = self(),
    Pids = [spawn(fun() -> Self ! {done, length(M:parse_string(Big))} end) || _ <- lists:seq(1, 50)],
    Lens = [receive {done, N} -> N after 120000 -> timeout end || _ <- Pids],
    check("50 processes at a time", [], lists:usort(Lens) =:= [200000]),
    Bad = try M:parse_string(not_a_binary) catch error:E -> E end,
    check("a bad argument gives ~p", [Bad], Bad =:= badarg),
    io:format("so_check: ok~n").

check(What, Args, true) ->
    io:format("so_check: " ++ What ++ ": ok~n", Args);
check(What, Args, false) ->
    io:format("so_check: " ++ What ++ ": FAIL~n", Args),
    halt(1).

%% The file of the release, with the checksum of the package.
fetch(Cpu, Abi, Lib) ->
    %% The calls by name put inets and ssl into the program of this script.
    _ = inets:start(),
    ok = ssl:start(),
    Ssl = [{verify, verify_peer}, {cacerts, public_key:cacerts_get()}, {depth, 5},
           {customize_hostname_check, [{match_fun, public_key:pkix_verify_hostname_match_fun(https)}]}],
    {ok, {{_, 200, _}, _, Tar}} =
        httpc:request(get, {?BASE ++ ?TARBALL(target(Cpu, Abi)), []}, [{ssl, Ssl}, {timeout, 120000}], [{body_format, binary}]),
    Sum = binary:encode_hex(crypto:hash(sha256, Tar), lowercase),
    check("the checksum of ~s", [?TARBALL(target(Cpu, Abi))], Sum =:= list_to_binary(sha256(Cpu, Abi))),
    {ok, [{_, So}]} = erl_tar:extract({binary, Tar}, [compressed, memory]),
    ok = filelib:ensure_dir(Lib),
    ok = file:write_file(Lib, So).

%% The module of the package: a stub for each NIF function, and on_load
%% with erlang:load_nif/2. LIB has no ".so": beam.com tries LIB.so.
module(Lib) ->
    Fs = funcs(),
    Src = ["-module('Elixir.RustyCSV.Native').\n",
           "-export([", lists:join(",", [io_lib:format("~s/~b", [N, A]) || {N, A} <- Fs]), "]).\n",
           "-on_load(init/0).\n",
           io_lib:format("init() -> erlang:load_nif(~p, 0).~n", [Lib]),
           [io_lib:format("~s(~s) -> erlang:nif_error(not_loaded).~n",
                          [N, lists:join(",", ["_" || _ <- lists:seq(1, A)])])
            || {N, A} <- Fs]],
    {ok, Toks, _} = erl_scan:string(lists:flatten(io_lib:format("~s", [Src]))),
    {ok, _, Bin} = compile:forms(forms(Toks, [], [])),
    Bin.

forms([], [], Acc) -> lists:reverse(Acc);
forms([{dot, _} = D | T], Cur, Acc) ->
    {ok, F} = erl_parse:parse_form(lists:reverse([D | Cur])),
    forms(T, [], [F | Acc]);
forms([H | T], Cur, Acc) -> forms(T, [H | Cur], Acc).
