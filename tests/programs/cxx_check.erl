%% The check of a NIF library of Linux in C++ (tests/cosmo/cxx_probe.cc)
%% with the libstdc++.so.6 of GCC in its folder. The loader
%% (c_src/cosmo/beam_com_nif_so.c) loads libstdc++.so.6 before the NIF and
%% gives it the names of glibc that it needs
%% (c_src/cosmo/beam_com_nif_glibc.c).
%%
%%   beam.com tests/programs/cxx_check.erl -- DIR
%%
%% DIR has the folders cxx_probe-x86_64 and cxx_probe-aarch64, each with
%% cxx_probe.so and libstdc++.so.6 (tests/cosmo/cxx_probe.sh). The program
%% loads the build of the CPU, and calls cxx/0: each part of libstdc++ that
%% works gives one bit. Then 20 processes call it at a time.
%%
%%   beam.com tests/programs/cxx_check.erl -- bundled DIR
%%
%% The same, with a copy of cxx_probe.so alone in a new folder: the
%% libstdc++.so.6 comes from the folder nif/CPU of the zip of beam.com
%% (LIBSTDCXX of scripts/steps.sh).
%%
%% Each line ends with "ok" (or "skip" on a system that cannot run the
%% library), and the last line is "cxx_check: ok".
-module(cxx_check).
-export([main/1]).

-define(M, cxx_probe).
-define(ALL, 262143).

parts() ->
    ["strings", "an exception of the NIF", "an exception of libstdc++", "a string stream",
     "std::thread", "a condition variable", "thread_local", "std::regex", "a wide stream",
     "an exception_ptr and std::async", "std::filesystem", "std::format",
     "std::cout and std::random_device", "std::float128_t", "std::locale(\"\")",
     "timed waits", "latch, barrier and future waits", "file streams"].

main(["bundled", Dir]) ->
    case lib(Dir) of
        skip ->
            skip();
        Lib ->
            Alone = filename:join(filename:dirname(Lib), "bundled-" ++ os:getpid()),
            ok = filelib:ensure_path(Alone),
            {ok, _} = file:copy(Lib ++ ".so", filename:join(Alone, "cxx_probe.so")),
            try
                run(filename:join(Alone, "cxx_probe"), "load with the libstdc++.so.6 of beam.com")
            after
                ok = file:delete(filename:join(Alone, "cxx_probe.so")),
                ok = file:del_dir(Alone)
            end
    end;
main([Dir]) ->
    case lib(Dir) of
        skip -> skip();
        Lib -> run(Lib, "load with libstdc++.so.6 of its folder")
    end.

%% The library of the CPU, with no ".so".
lib(Dir) ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"aarch64" ++ _, {unix, Os}} when Os =:= linux; Os =:= windows ->
            filename:join([Dir, "cxx_probe-aarch64", "cxx_probe"]);
        {"x86_64" ++ _, _} ->
            filename:join([Dir, "cxx_probe-x86_64", "cxx_probe"]);
        _ ->
            skip
    end.

skip() ->
    io:format("cxx_check: aarch64: the library is for aarch64 on Linux "
              "and Windows: skip~n"),
    io:format("cxx_check: ok~n").

run(Lib, Load) ->
    {module, ?M} = code:load_binary(?M, "cxx_probe.erl", module(Lib)),
    check(Load, [], true),
    V = ?M:cxx(),
    Missing = [P || {I, P} <- lists:enumerate(0, parts()), V band (1 bsl I) =:= 0],
    check("~b parts of libstdc++~s", [length(parts()), missing(Missing)], V =:= ?ALL),
    Self = self(),
    Pids = [spawn(fun() -> Self ! {done, ?M:cxx()} end) || _ <- lists:seq(1, 20)],
    Rs = [receive {done, R} -> R after 120000 -> timeout end || _ <- Pids],
    check("20 processes at a time", [], lists:usort(Rs) =:= [?ALL]),
    io:format("cxx_check: ok~n").

missing([]) -> "";
missing(Parts) -> ", not: " ++ lists:join(", ", Parts).

check(What, Args, true) ->
    io:format("cxx_check: " ++ What ++ ": ok~n", Args);
check(What, Args, false) ->
    io:format("cxx_check: " ++ What ++ ": FAIL~n", Args),
    halt(1).

%% The module: a stub for cxx/0, and on_load with erlang:load_nif/2. LIB
%% has no ".so": beam.com tries LIB.so.
module(Lib) ->
    Src = ["-module(cxx_probe).\n-export([cxx/0]).\n-on_load(init/0).\n",
           io_lib:format("init() -> erlang:load_nif(~p, 0).~n", [Lib]),
           "cxx() -> erlang:nif_error(not_loaded).\n"],
    {ok, Toks, _} = erl_scan:string(lists:flatten(Src)),
    {ok, _, Bin} = compile:forms(forms(Toks, [], [])),
    Bin.

forms([], [], Acc) -> lists:reverse(Acc);
forms([{dot, _} = D | T], Cur, Acc) ->
    {ok, F} = erl_parse:parse_form(lists:reverse([D | Cur])),
    forms(T, [], [F | Acc]);
forms([H | T], Cur, Acc) -> forms(T, [H | Cur], Acc).
