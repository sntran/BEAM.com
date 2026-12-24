%% Runs a program that "beam.com build" made from one .erl file (or one
%% Elixir file).
%%
%% The application of the program has {mod, {beam_com_script, Module}}.
%% When the release has started, Module:main/1 gets the command line
%% arguments, as with escript. The program halts with status 0 when
%% main/1 returns, and with status 127 on an exception.
-module(beam_com_script).
-behaviour(application).
-behaviour(supervisor).

-export([start/2, stop/1, main/1, init/1, extract/1, env/1, epipe/2]).

-ifdef(TEST).
-export([extract/2, watch/2, platform/0, platform_file/2]).
-endif.

%% The exit status of a program whose standard output has no reader, as
%% a C program that SIGPIPE stops: 128 + 13.
-define(SIGPIPE_STATUS, 141).

%% The entry of an application program ("beam.com build --main MODULE"):
%% vm.args has "-s beam_com_script main MODULE". init calls this during
%% the boot, so the program runs in its own process, after the boot.
main([Module]) ->
    _ = spawn(fun() -> run(Module) end),
    ok.

%% The variables of --env and --env-file of the build ([{Name, Value}],
%% beam_com_build:build_env/1). The boot script calls this before the
%% config providers. A variable of the environment of the start wins, as
%% with --env-file of Deno.
env(Vars) ->
    [os:putenv(Name, Value) || {Name, Value} <- Vars, os:getenv(Name) =:= false],
    ok.

%% The application beam_com_script itself: it copies the priv
%% directories that other programs must read (see extract/2), and has an
%% empty supervisor.
start(_Type, boot) ->
    extract(application:get_env(beam_com_script, extract, [])),
    supervisor:start_link(?MODULE, []);
start(_Type, Module) ->
    {ok, spawn(fun() -> run(Module) end)}.

stop(_State) ->
    ok.

run(Module) ->
    wait_for_boot(),
    watch_user(),
    Elixir = lists:prefix("Elixir.", atom_to_list(Module)),
    Args = case Elixir of
               %% Elixir programs get binaries, as from System.argv/0.
               true -> [unicode:characters_to_binary(A) || A <- init:get_plain_arguments()];
               false -> init:get_plain_arguments()
           end,
    Status = try Module:main(Args) of
                 _ -> 0
             catch
                 Class:Reason:Stack ->
                     io:put_chars(standard_error,
                                  ["beam.com: ", format(Elixir, Class, Reason, Stack), "\n"]),
                     127
             end,
    erlang:halt(Status).

format(true, Class, Reason, Stack) ->
    'Elixir.Exception':format(Class, Reason, Stack);
format(false, Class, Reason, Stack) ->
    erl_error:format_exception(Class, Reason, Stack).

%% When the reader of the standard output goes away (for example
%% "program | head -1"), a write gets EPIPE: user_drv logs "Writer crashed
%% (epipe)" and stops, and user stops with it. Nothing starts user again.
%% The program writes through its application master, which sends each
%% request to the dead user, so the request waits forever. Thus, when user
%% stops while the program runs, the program stops with the status of a C
%% program that SIGPIPE stops, and with no message (epipe/2). At a stop of
%% the system (init:stop/0), user stops too: that is not this case.
watch_user() ->
    case whereis(user) of
        undefined ->
            ok;
        User ->
            _ = logger:add_primary_filter(beam_com_epipe, {fun ?MODULE:epipe/2, []}),
            watch(User, fun erlang:halt/1)
    end.

%% A process that calls Halt(141) when User stops, except in a stop of
%% the system. Halt is erlang:halt/1, or a fun of a test.
watch(User, Halt) ->
    _ = spawn(fun() ->
                      Ref = monitor(process, User),
                      receive
                          {'DOWN', Ref, process, User, _} ->
                              case init:get_status() of
                                  {stopping, _} -> ok;
                                  _ -> Halt(?SIGPIPE_STATUS)
                              end
                      end
              end),
    ok.

%% The logger filter of watch_user/0: no report of user_drv for a reader
%% of the standard output that went away. The default handler would also
%% write "Failed to write log message to stdout" to standard error.
epipe(#{msg := {"Writer crashed (~p)", [epipe]}}, _) -> stop;
epipe(Event, _) -> Event.

wait_for_boot() ->
    case init:get_status() of
        {started, _} ->
            ok;
        _ ->
            receive after 10 -> wait_for_boot() end
    end.

init([]) ->
    {ok, {#{}, []}}.

%% The copies of the priv directories of Entries (see extract/2). The
%% application calls it at its start. The boot script of a release with
%% --extract-priv calls it after the start of stdlib, before the other
%% applications start (beam_com_build:boot_extract/5).
extract(Entries) ->
    Cache = cache_dir(),
    [extract(Entry, Cache) || Entry <- Entries],
    ok.

%% A priv directory as real files: other programs (sh, a port program,
%% a tool that reads a data file) cannot read /zip. The builder lists
%% the applications whose priv has an executable file, or that
%% --extract-priv names, as {App, Vsn, Hash, Executables}. The files are
%% copied once to CACHE/priv/HASH/PLATFORM/APP-VSN/priv (read-only;
%% executable where they were), and the code path of App points there,
%% so that code:priv_dir(App) is that directory. The code stays in /zip:
%% the ebin/ of /zip stays in the code path, after the empty one.
%%
%% A program of -o has the precompiled NIFs of each platform: the build
%% of a platform is in a folder beam_com-PLATFORM beside the NIF
%% (beam_com_rustler:platforms/1). The copy has only the folders of this
%% system (platform/0), and the loader of beam.com takes the NIF there
%% first (c_src/cosmo/beam_com_nif.c).
extract({App, Vsn, Hash, Executables}, Cache) ->
    Name = atom_to_list(App) ++ "-" ++ Vsn,
    Dir = filename:join([Cache, "priv", Hash, platform(), Name]),
    Priv = filename:join(Dir, "priv"),
    ZipEbin = code:lib_dir(App) ++ "/ebin",
    From = filename:join(code:lib_dir(App), "priv"),
    case filelib:is_dir(Priv) of
        true -> ok;
        false -> copy(From, Dir, Executables)
    end,
    ok = filelib:ensure_path(filename:join(Dir, "ebin")),
    true = code:replace_path(App, filename:join(Dir, "ebin")),
    true = code:add_pathz(ZipEbin),
    ok.

%% Copy into a new directory, then rename it: two programs that start at
%% the same time do not see a half-copied directory.
copy(From, Dir, Executables) ->
    Tmp = Dir ++ ".tmp." ++ os:getpid(),
    TmpPriv = filename:join(Tmp, "priv"),
    ok = filelib:ensure_path(TmpPriv),
    Platform = platform(),
    Files = [F || F <- filelib:wildcard("**", From), filelib:is_regular(filename:join(From, F)),
                  platform_file(F, Platform)],
    [begin
         Target = filename:join(TmpPriv, F),
         ok = filelib:ensure_dir(Target),
         {ok, _} = file:copy(filename:join(From, F), Target),
         Mode = case lists:member(F, Executables) of
                    true -> 8#555;
                    false -> 8#444
                end,
         case file:change_mode(Target, Mode) of
             ok -> ok;
             %% Cosmopolitan has no chmod() on Windows, where the modes
             %% do not decide what runs.
             {error, enosys} -> ok
         end
     end || F <- Files],
    case file:rename(Tmp, Dir) of
        ok -> ok;
        {error, _} ->
            %% Another program made it first.
            _ = file:del_dir_r(Tmp),
            ok
    end.

%% The platform of the precompiled NIFs that this system loads, as the
%% loader of beam.com finds it (bcn_platform() of
%% c_src/cosmo/beam_com_nif.c): aarch64-darwin on Apple silicon,
%% aarch64-linux on another system on aarch64 (Linux, Windows), and
%% x86_64-linux on each system on x86_64.
platform() ->
    case {erlang:system_info(system_architecture), os:type()} of
        {"aarch64" ++ _, {unix, darwin}} -> "aarch64-darwin";
        {"aarch64" ++ _, _} -> "aarch64-linux";
        _ -> "x86_64-linux"
    end.

%% False for a file in the folder of the build of another platform.
platform_file(File, Platform) ->
    lists:all(fun("beam_com-" ++ P) -> P =:= Platform;
                 (_) -> true
              end, tl(lists:reverse(filename:split(File)))).

cache_dir() ->
    case os:getenv("BEAM_COM_CACHE") of
        Dir when is_list(Dir), Dir =/= "" -> Dir;
        _ -> filename:basedir(user_cache, "beam.com")
    end.
