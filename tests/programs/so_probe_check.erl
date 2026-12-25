%% The probe of the registers of a precompiled NIF library of Linux for
%% aarch64 (tests/cosmo/so_probe.c): each function of the library puts
%% other values in x18 and x28 before it returns, and before its calls of
%% beam.com. On Windows on ARM64, x18 holds the address of the TEB, so the
%% loader (c_src/cosmo/beam_com_nif_so.c) must give it back at each call of
%% the program and at each return to it. On Linux, the same checks run with
%% the normal stubs.
%%
%%   beam.com tests/programs/so_probe_check.erl -- DIR
%%
%% DIR has so_probe.so and so_probe_x86_64.so, and the libraries that they
%% need (libso_probe_dep*.so): build.yml builds them.
%% The program loads the build of the CPU. It makes the module
%% so_probe with the functions of the NIF and calls them: calls of the
%% program, threads of pthread_create() with a key destructor and
%% pthread_once(), the locks of C++ as an older g++ takes them, the kinds
%% of a mutex and the condition variables, qsort() with a function of the
%% library, resources with a destructor, enif_schedule_nif(), threads of enif_thread_create(),
%% setjmp() and longjmp() with the signal mask, sigaction() and the
%% signals of Linux,
%% nftw(), the unwinder (a personality routine, the cleanup of an
%% exception, a backtrace), the libraries in the folder of the NIF
%% (tests/cosmo/so_probe_dep.c) and dlopen() of them, and 50 processes at
%% a time. It also
%% loads so_probe_ie.so or so_probe_ie_x86_64.so (tests/cosmo/so_probe_ie.c),
%% with the thread-local data of the initial exec model.
%%
%% Each line ends with "ok" (or "skip" on a system that cannot run the
%% library), and the last line is "so_probe_check: ok".
-module(so_probe_check).
-export([main/1]).

-define(M, so_probe).

funcs() ->
    [{regs, 0}, {threads, 1}, {sort, 1}, {resource, 0}, {dtors, 0}, {schedule, 1},
     {enif_thread, 1}, {jump, 0}, {sig, 0}, {walk, 1}, {unwind, 0}, {mask, 0}, {deps, 0},
     {dl, 0}, {raw, 0}, {raw2, 0}, {ep, 0}, {ep_raw, 0}, {ep2, 0}, {vm, 0},
     {fault, 0}, {net, 0}, {certs, 0},
     {tty, 0}, {locks, 0}, {mutex, 0}, {mem, 0}].

%% so_probe.so is the build for aarch64, so_probe_x86_64.so the build for
%% x86_64. beam.com loads a library of Linux on x86_64 on each system,
%% and on aarch64 on Linux and Windows.
main([Dir]) ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"aarch64" ++ _, {unix, Os}} when Os =:= linux; Os =:= windows ->
            run(filename:join(Dir, "so_probe"));
        {"x86_64" ++ _, _} ->
            run(filename:join(Dir, "so_probe_x86_64"));
        _ ->
            io:format("so_probe_check: aarch64: the library is for aarch64 on Linux "
                      "and Windows: skip~n"),
            io:format("so_probe_check: ok~n")
    end.

run(Lib) ->
    Dir = filename:dirname(Lib),
    {module, ?M} = code:load_binary(?M, "so_probe.erl", module(Lib)),
    check("load", [], true),
    check("1000 calls of the program", [],
          lists:usort([?M:regs() || _ <- lists:seq(1, 1000)]) =:= [ok]),
    {16, Dtors, Onces} = ?M:threads(16),
    check("16 threads, ~b key destructors, ~b call of pthread_once", [Dtors, Onces],
          Dtors =:= 16 andalso Onces =:= 1),
    Locks = ?M:locks(),
    check("4 threads with the locks of an older g++ (~b)", [Locks], Locks =:= 7),
    Mutex = ?M:mutex(),
    check("the mutexes and condition variables of Linux (~b)", [Mutex], Mutex =:= 127),
    L = [rand:uniform(1000000) || _ <- lists:seq(1, 10000)],
    check("qsort of 10000 integers", [], ?M:sort(L) =:= lists:sort(L)),
    resources(1000),
    check("1000 calls through enif_schedule_nif", [], ?M:schedule(1000) =:= 1000),
    check("8 threads of enif_thread_create", [], ?M:enif_thread(8) =:= 8),
    check("setjmp and longjmp of the library, 3 forms", [], ?M:jump() =:= 3),
    check("sigaction, raise and pthread_sigmask of Linux", [], ?M:sig() =:= 4),
    walk(Dir),
    check("the signal mask of sigsetjmp and siglongjmp", [], ?M:mask() =:= 2),
    check("2 libraries in the folder of the NIF", [], ?M:deps() =:= 12),
    check("dlopen, dlsym, dlerror and dladdr of a library", [], ?M:dl() =:= 7),
    check("raw system calls of Linux (~b)", [?M:raw()], ?M:raw() =:= 31),
    Raw2 = ?M:raw2(),
    check("raw system calls of Linux for files (~b)", [Raw2], Raw2 =:= 524287),
    epoll(ep, "epoll and eventfd of Linux"),
    epoll(ep_raw, "raw system calls of epoll and eventfd"),
    more(ep2, "more of epoll and eventfd", 4095, []),
    more(vm, "64 mappings of 4 GB with PROT_NONE", 127, [darwin, freebsd, netbsd, openbsd]),
    mem(Dir),
    Net = ?M:net(),
    check("the network functions of Linux (~b)", [Net], Net =:= 4095),
    certs(),
    Tty = ?M:tty(),
    check("the settings of a terminal (~b)", [Tty],
          Tty =:= case os:type() of {_, windows} -> 1; _ -> 127 end),
    Fault = ?M:fault(),
    check("handlers of SIGSEGV and SIGILL, and new code (~b)", [Fault], Fault =:= 7),
    alone(Lib),
    initial_exec(Lib),
    {Unwind, Pers, Cleanups, Frames, Stub, Kept} = ?M:unwind(),
    check("the unwinder: 2 personality routines, a cleanup, and ~b frames", [Frames],
          Unwind =:= 5 andalso Pers >= 2 andalso Cleanups =:= 1 andalso Frames >= 2
          andalso Stub =:= stub() andalso Kept =:= stub()),
    Self = self(),
    Pids = [spawn(fun() ->
                          R = [?M:regs() || _ <- lists:seq(1, 100)],
                          S = ?M:sort([3, 1, 2]),
                          T = ?M:schedule(100),
                          Self ! {done, {lists:usort(R), S, T}}
                  end) || _ <- lists:seq(1, 50)],
    Rs = [receive {done, R} -> R after 120000 -> timeout end || _ <- Pids],
    check("50 processes at a time", [], lists:usort(Rs) =:= [{[ok], [1, 2, 3], 100}]),
    io:format("so_probe_check: ok~n").

%% On Windows, SSL_CERT_FILE of the library is the file of the root
%% certificates of Windows that beam.com makes (docs/NIFS.md), and the
%% environment of the program does not have the variable. A library of
%% another system looks for the certificates in the folders of Linux.
certs() ->
    What = "the root certificates of Windows",
    case {os:type(), os:getenv("SSL_CERT_FILE")} of
        {{unix, windows}, false} -> check(What, [], ?M:certs() =:= 1);
        _ -> io:format("so_probe_check: ~ts: skip~n", [What])
    end.

%% epoll and eventfd of Linux, as mio of Tokio uses them, with the
%% functions of glibc (ep/0) and with raw system calls (ep_raw/0): each
%% gives 9.
epoll(F, What) ->
    R = ?M:F(),
    check(What ++ " (~b)", [R], R =:= 9).

%% ep2/0: more of epoll and eventfd, on TCP sockets and between two
%% threads. vm/0: the memory of wasmtime, which needs
%% mremap(): on Linux, and on Windows from the loader (docs/NIFS.md). SKIP
%% has the systems that do not run it.
more(F, What, Want, Skip) ->
    R = case lists:member(element(2, os:type()), Skip) of
            true -> skip;
            false -> ?M:F()
        end,
    check(What ++ " (~p)", [R], R =:= skip orelse R =:= Want).

%% The NIF with no libraries in its folder: the load fails, and the error
%% names the library. The module so_probe_alone keeps the result of
%% erlang:load_nif/2 in a persistent term.
alone(Lib) ->
    Dir = filename:join(filename:dirname(Lib), "alone-" ++ os:getpid()),
    Alone = filename:join(Dir, filename:basename(Lib)),
    ok = filelib:ensure_path(Dir),
    {ok, _} = file:copy(Lib ++ ".so", Alone ++ ".so"),
    Src = ["-module(so_probe_alone).\n-on_load(init/0).\n",
           io_lib:format("init() -> persistent_term:put(so_probe_alone, erlang:load_nif(~p, 0)), ok.~n",
                         [Alone])],
    {ok, Toks, _} = erl_scan:string(lists:flatten(Src)),
    {ok, _, Bin} = compile:forms(forms(Toks, [], [])),
    {module, so_probe_alone} = code:load_binary(so_probe_alone, "so_probe_alone.erl", Bin),
    R = persistent_term:get(so_probe_alone),
    ok = file:delete(Alone ++ ".so"),
    ok = file:del_dir(Dir),
    Text = case R of
               {error, {_, T}} when is_list(T) -> T;
               _ -> ""
           end,
    check("a library that is not in the folder: an error that names it", [],
          string:find(Text, "libso_probe_dep") =/= nomatch
          andalso string:find(Text, "which is not in its folder") =/= nomatch).

%% The thread-local data of the initial exec model: 20 processes call
%% ie/0 at a time, and each call gives 5. On x86_64, the loader loads the
%% library on Linux, FreeBSD, NetBSD and OpenBSD: on Windows and macOS,
%% the error names the model.
initial_exec(Lib) ->
    Ie = filename:join(filename:dirname(Lib),
                       "so_probe_ie" ++ lists:nthtail(length("so_probe"), filename:basename(Lib))),
    Src = ["-module(so_probe_ie).\n-export([ie/0, forms/0]).\n-on_load(init/0).\n",
           io_lib:format("init() -> persistent_term:put(so_probe_ie, erlang:load_nif(~p, 0)), ok.~n",
                         [Ie]),
           "ie() -> erlang:nif_error(not_loaded).\nforms() -> erlang:nif_error(not_loaded).\n"],
    {ok, Toks, _} = erl_scan:string(lists:flatten(Src)),
    {ok, _, Bin} = compile:forms(forms(Toks, [], [])),
    {module, so_probe_ie} = code:load_binary(so_probe_ie, "so_probe_ie.erl", Bin),
    Ok = case persistent_term:get(so_probe_ie) of
             ok ->
                 Self = self(),
                 Pids = [spawn(fun() -> Self ! {ie, {so_probe_ie:ie(), so_probe_ie:forms()}} end)
                         || _ <- lists:seq(1, 20)],
                 lists:usort([receive {ie, V} -> V after 120000 -> timeout end
                              || _ <- Pids]) =:= [{5, 4095}];
             _ ->
                 false
         end,
    check("the initial exec model of thread-local data", [], Ok).

%% On Windows on ARM64, the slot of the personality routine holds an
%% enter stub, and x18 comes back after each personality routine.
stub() ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"aarch64" ++ _, {unix, windows}} -> 1;
        _ -> 0
    end.

%% nftw() of a folder with 3 files of 5 bytes and a folder in it.
walk(Dir) ->
    W = filename:join(Dir, "walk-" ++ os:getpid()),
    Files = [filename:join(W, "a"), filename:join(W, "b"), filename:join([W, "sub", "c"])],
    ok = filelib:ensure_path(filename:join(W, "sub")),
    [ok = file:write_file(F, <<"12345">>) || F <- Files],
    R = ?M:walk(unicode:characters_to_binary(cosmo_path(W))),
    [ok = file:delete(F) || F <- Files],
    ok = file:del_dir(filename:join(W, "sub")),
    ok = file:del_dir(W),
    check("nftw of 3 files and 2 folders", [], R =:= 32).

%% The path of Cosmopolitan for the library on Windows: "/D/a/b" for
%% "D:\a\b". The C library of Linux takes the second form as a relative
%% path.
cosmo_path([D, $: | Rest]) when (D >= $A andalso D =< $Z) orelse (D >= $a andalso D =< $z) ->
    [$/, D | [case C of $\\ -> $/; _ -> C end || C <- Rest]];
cosmo_path(Path) ->
    Path.

%% The program writes binaries with memory of the library to a file (C99
%% of docs/UPSTREAM.md).
mem(Dir) ->
    {A, B} = ?M:mem(),
    File = filename:join(Dir, "so_probe_mem.bin"),
    Results = [file:write_file(File, Data) =:= ok andalso
               file:read_file(File) =:= {ok, iolist_to_binary(Data)} || Data <- [A, B, [A, "x", B]]],
    _ = file:delete(File),
    check("a file with memory of the library", [],
          A =:= binary:copy(<<"m">>, 65536) andalso A =:= B andalso Results =:= [true, true, true]).

%% N resources: the garbage collection of the process runs their
%% destructors.
resources(N) ->
    Before = ?M:dtors(),
    Self = self(),
    Pid = spawn(fun() ->
                        _ = [?M:resource() || _ <- lists:seq(1, N)],
                        Self ! made
                end),
    receive made -> ok after 60000 -> exit(timeout) end,
    Ref = monitor(process, Pid),
    receive {'DOWN', Ref, process, Pid, _} -> ok after 60000 -> exit(timeout) end,
    erlang:garbage_collect(),
    check("~b resources and their destructors", [N], wait_dtors(Before + N, 500)).

wait_dtors(Want, 0) ->
    ?M:dtors() >= Want;
wait_dtors(Want, Tries) ->
    case ?M:dtors() >= Want of
        true -> true;
        false -> timer:sleep(10), wait_dtors(Want, Tries - 1)
    end.

check(What, Args, true) ->
    io:format("so_probe_check: " ++ What ++ ": ok~n", Args);
check(What, Args, false) ->
    io:format("so_probe_check: " ++ What ++ ": FAIL~n", Args),
    halt(1).

%% The module: a stub for each NIF function, and on_load with
%% erlang:load_nif/2. LIB has no ".so": beam.com tries LIB.so.
module(Lib) ->
    Fs = funcs(),
    Src = ["-module(so_probe).\n",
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
