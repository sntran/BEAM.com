%% A precompiled NIF library of Rust from Hex that names much of the std
%% of Rust for glibc (the process, the network and the files): the
%% library of ex_keccak 0.7.8 for the CPU and glibc, as
%% rustler_precompiled gets it. The loader of the libraries of Linux
%% (c_src/cosmo/beam_com_nif_so.c) must give it each name, also a name
%% that it never calls (c_src/cosmo/beam_com_nif_glibc.c).
%%
%%   beam.com tests/programs/keccak_check.erl -- DIR
%%
%% When DIR has no libexkeccak.so, the program gets the file of the
%% release of ex_keccak and checks its SHA-256 (the checksum file of the
%% package on Hex). Then it makes the module Elixir.ExKeccak, as the
%% Elixir code of the package does, and calls hash_256/1: two hashes of
%% Keccak-256 and 50 processes at a time.
%%
%% Each line ends with "ok" (or "skip" on a system that cannot run the
%% library), and the last line is "keccak_check: ok".
-module(keccak_check).
-export([main/1]).

-define(BASE, "https://github.com/exWeb3/ex_keccak/releases/download/v0.7.8/").
-define(TARBALL(Cpu), "libexkeccak-v0.7.8-nif-2.16-" ++ Cpu ++ "-unknown-linux-gnu.so.tar.gz").
-define(M, 'Elixir.ExKeccak').

%% The checksums of checksum-Elixir.ExKeccak.exs of ex_keccak 0.7.8.
sha256("x86_64") -> "d448f90610b3b342b0f22dc4426e7fd3ee9a5c3e19ad1c566c4381e459be3566";
sha256("aarch64") -> "59785df63bdf8f4b193602784e11378953e23ee26e00bae2505702a74b70602a".

main([Dir]) ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"x86_64" ++ _, _} ->
            run("x86_64", Dir);
        {"aarch64" ++ _, {unix, Os}} when Os =:= linux; Os =:= windows ->
            run("aarch64", Dir);
        _ ->
            io:format("keccak_check: aarch64: the code of aarch64 for Linux runs only on "
                      "Linux and Windows: skip~n"),
            io:format("keccak_check: ok~n")
    end.

run(Cpu, Dir) ->
    Lib = filename:join(Dir, "libexkeccak.so"),
    case filelib:is_regular(Lib) of
        true -> ok;
        false -> fetch(Cpu, Lib)
    end,
    {module, ?M} = code:load_binary(?M, "ex_keccak.erl", module(filename:rootname(Lib))),
    check("load", [], true),
    Empty = binary:encode_hex(?M:hash_256(<<>>), lowercase),
    Abc = binary:encode_hex(?M:hash_256(<<"abc">>), lowercase),
    check("Keccak-256 of two inputs", [],
          Empty =:= <<"c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470">>
          andalso Abc =:= <<"4e03657aea45a94fc7d47ba826c8d667c0d1e6e33a64a036ec44f58fa12d6c45">>),
    Self = self(),
    Pids = [spawn(fun() -> Self ! {done, ?M:hash_256(<<I:32>>)} end) || I <- lists:seq(1, 50)],
    Rs = [receive {done, R} -> R after 120000 -> timeout end || _ <- Pids],
    check("50 processes at a time", [], lists:all(fun(R) -> byte_size(R) =:= 32 end, Rs)),
    io:format("keccak_check: ok~n").

check(What, Args, true) ->
    io:format("keccak_check: " ++ What ++ ": ok~n", Args);
check(What, Args, false) ->
    io:format("keccak_check: " ++ What ++ ": FAIL~n", Args),
    halt(1).

%% The file of the release, with the checksum of the package.
fetch(Cpu, Lib) ->
    %% The calls by name put inets and ssl into the program of this script.
    _ = inets:start(),
    ok = ssl:start(),
    Ssl = [{verify, verify_peer}, {cacerts, public_key:cacerts_get()}, {depth, 5},
           {customize_hostname_check, [{match_fun, public_key:pkix_verify_hostname_match_fun(https)}]}],
    {ok, {{_, 200, _}, _, Tar}} =
        httpc:request(get, {?BASE ++ ?TARBALL(Cpu), []}, [{ssl, Ssl}, {timeout, 120000}],
                      [{body_format, binary}]),
    Sum = binary:encode_hex(crypto:hash(sha256, Tar), lowercase),
    check("the checksum of ~s", [?TARBALL(Cpu)], Sum =:= list_to_binary(sha256(Cpu))),
    {ok, [{_, So}]} = erl_tar:extract({binary, Tar}, [compressed, memory]),
    ok = filelib:ensure_dir(Lib),
    ok = file:write_file(Lib, So).

%% The module of the package: a stub of hash_256/1, and on_load with
%% erlang:load_nif/2. LIB has no ".so": beam.com tries LIB.so.
module(Lib) ->
    Src = ["-module('Elixir.ExKeccak').\n-export([hash_256/1]).\n-on_load(init/0).\n",
           io_lib:format("init() -> erlang:load_nif(~p, 0).~n", [Lib]),
           "hash_256(_) -> erlang:nif_error(not_loaded).\n"],
    {ok, Toks, _} = erl_scan:string(lists:flatten(Src)),
    {ok, _, Bin} = compile:forms(forms(Toks, [], [])),
    Bin.

forms([], [], Acc) -> lists:reverse(Acc);
forms([{dot, _} = D | T], Cur, Acc) ->
    {ok, F} = erl_parse:parse_form(lists:reverse([D | Cur])),
    forms(T, [], [F | Acc]);
forms([H | T], Cur, Acc) -> forms(T, [H | Cur], Acc).
