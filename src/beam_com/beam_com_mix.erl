%% beam.com DIR -o FILE for a Mix project that needs Mix itself, such as
%% a new Phoenix app: Mix gets the deps, compiles the project, runs the
%% alias assets.deploy, and makes a release. The builder then reads the
%% directory of the release, as for "beam.com _build/prod/rel/NAME -o
%% FILE". The user runs no Mix task first.
%%
%% Mix runs in a child: this executable with "elixir -e" (child/0), in
%% the directory of the project and with the environment of the user
%% (git, the keys of SSH and Hex, the proxy). Thus the state of Mix
%% (the project stack, the compiled modules, the config of the
%% applications) stays out of the builder. The child writes deps/,
%% _build/ and mix.lock in the project, as Mix does, so a second build
%% gets the deps and the compiled code again.
%%
%% The release has include_erts: false, because Mix cannot copy ERTS
%% from /zip. The child sets it and the path of the release with
%% Mix.Project.in_project/4, so mix.exs does not change, and the other
%% options of the release stay.
-module(beam_com_mix).

-export([reasons/1, release/2, child/0]).
%% The hooks of Mix in the tools of Elixir (patches/elixir/0004 to 0007).
-export([start_hook/1, compiled/0, started/0, rebar_config/2, compilers/1, linked/0]).
-export([with_code_path/1]).

-define(NPM, "https://registry.npmjs.org").
%% The metadata of one version of a package on npm has some KB.
-define(NPM_META_MAX, 1024 * 1024).
%% The tarball of @esbuild/win32-x64 has about 4 MB, and about 11 MB
%% without compression (0.25.4).
-define(ESBUILD_MAX, 64 * 1024 * 1024).
-define(ESBUILD_UNPACKED, 128 * 1024 * 1024).
%% The program of tailwindcss for Windows x64 (one file of Bun) has
%% about 110 MB (4.3). The URL is the URL of the Hex package tailwind.
-define(TAILWIND, "https://github.com/tailwindlabs/tailwindcss/releases/download/v").
-define(TAILWIND_MAX, 512 * 1024 * 1024).
%% The time limit of that download: 10 minutes, for a slow network. The
%% default of beam_com_hex:http/5 is 60 s for the complete request. On the
%% Windows runners of CI, the download took about 3 minutes before the fix
%% of C59 of docs/UPSTREAM.md, and about 2 s after it. The limit of 120 s
%% with no data stays.
-define(TAILWIND_TIMEOUT, 10 * 60 * 1000).
%% The replacement of a byte that is not UTF-8 in the output of Mix.
-define(BAD_CHAR, <<16#FFFD/utf8>>).

-ifdef(TEST).
-export([reasons/2, releases/3, child_env/3, hex_deps/1, has_alias/2, no_input/1,
         asset_tools/2, esbuild_exe/3, esbuild_exe/4, tailwind_exe/3, tailwind_version/1, verify_npm/4, npm_keys/0, cache_env/1,
         windows_assets/2, steps/5, relay/1, status/1, watch_input/2, write_nif_files/3,
         deps/2, compiled/4, dependency/2, started/2, git_client/2, git_scm/2]).
-endif.

%% The parts of a Mix project that only Mix can build: [] for a project
%% that the builder compiles itself (beam_com_elixir).
reasons(Dir) ->
    reasons(Dir, beam_com_elixir:mix_config(Dir)).

reasons(Dir, Config) ->
    All = dep_opts(proplists:get_value(deps, Config, [])),
    Deps = [Name || {Name, Opts} <- All, in_prod(Opts), not_hex(Opts)],
    %% The own Hex client gets only packages of hex.pm. A lock entry of
    %% another repository can be of a dep of a private package.
    NotProd = [Name || {Name, Opts} <- All, not in_prod(Opts)],
    Repo = lists:usort([Name || {Name, Opts} <- All, in_prod(Opts), other_repo(Opts)]
                       ++ (lock_repos(Dir) -- NotProd)),
    [runtime_exs || filelib:is_regular(filename:join([Dir, "config", "runtime.exs"]))]
        ++ [{deps, Deps} || Deps =/= []]
        ++ [{repo, Repo} || Repo =/= []]
        ++ [compilers || proplists:is_defined(compilers, Config)]
        ++ ['assets.deploy' || has_alias(Config, 'assets.deploy')].

%% Make the release of the project Dir with Mix: the directory of the
%% release. Opts: out (the directory of the release, else a new
%% temporary directory), nif_platforms (all, the default: the release
%% gets the precompiled NIFs of each platform, see platform_builds/0; or
%% host), nif_edge (none, the default, or as beam_com_cc:edge/1), and exe (the path of this executable, for the tests). On an
%% error, this function closes the port (the child then stops, see
%% watch_input/2) and removes Out.
release(Dir0, Opts) ->
    %% The child starts in Dir, so a relative path is not correct there.
    Dir = filename:absname(Dir0),
    %% Not maps:get/3: it makes the default directory also when the
    %% caller gives one.
    Out = case Opts of
              #{out := O} -> O;
              _ -> beam_com_build:temp_dir("mix_release")
          end,
    Exe = case Opts of
              #{exe := E} -> E;
              _ -> beam_com_build:executable()
          end,
    %% The child writes the packages of beam_com_build:missing_nif/1 there.
    Missing = Out ++ ".missing",
    Nifs = [{"BEAM_COM_NIF_PLATFORMS", atom_to_list(maps:get(nif_platforms, Opts, all))},
            {"BEAM_COM_NIF_EDGE", atom_to_list(maps:get(nif_edge, Opts, none))},
            {"BEAM_COM_MISSING_NIFS", Missing}],
    try
        Release = release(Dir0, Dir, Out, Exe, Nifs),
        [beam_com_build:missing_nif(Name) || {ok, Names} <- [file:consult(Missing)], Name <- Names],
        Release
    catch
        Class:Reason:Stack ->
            _ = file:del_dir_r(Out),
            erlang:raise(Class, Reason, Stack)
    after
        file:delete(Missing)
    end.

release(Dir0, Dir, Out, Exe, Nifs) ->
    %% Not through /bin/sh: the sh of NetBSD and OpenBSD cannot start an
    %% APE file, and the execve() of this executable can.
    Port = open_port({spawn_executable, Exe},
                     [{args, ["elixir", "-e", ":beam_com_mix.child()"]},
                      {env, child_env(Dir, Out, os:getenv("MIX_ENV"))
                           ++ cache_env(os:getenv("BEAM_COM_CACHE")) ++ Nifs},
                      {cd, Dir}, exit_status, stderr_to_stdout, binary]),
    Status = try relay(Port)
             after
                 %% The port is closed after its exit status.
                 try port_close(Port) catch error:badarg -> ok end
             end,
    case Status of
        0 ->
            case file:list_dir(Out) of
                {ok, [Name]} -> filename:join(Out, Name);
                _ -> throw({error, "~ts: Mix made no release in ~ts", [Dir0, Out]})
            end;
        _ ->
            throw({error, "~ts: Mix did not make a release (exit status ~p)", [Dir0, Status]})
    end.

%% MIX_ENV of the user, else prod.
child_env(Dir, Out, MixEnv) ->
    [{"BEAM_COM_MIX_DIR", Dir}, {"BEAM_COM_MIX_OUT", Out}]
        ++ [{"MIX_ENV", "prod"} || MixEnv =:= false orelse MixEnv =:= ""].

%% The child starts in the directory of the project. There, a relative
%% BEAM_COM_CACHE names a directory in the project, and the files that
%% the child writes in it are inputs of the next run (a run then builds
%% again with no change). So the child gets the absolute path.
cache_env(Cache) when Cache =:= false; Cache =:= "" ->
    [];
cache_env(Cache) ->
    [{"BEAM_COM_CACHE", filename:absname(Cache)}].

%% The output of Mix, as it comes. A port read can divide a character
%% of UTF-8, so the incomplete end of a part waits for the next part. A
%% byte that is not UTF-8 (for example of a code page of Windows) becomes
%% U+FFFD: io:put_chars/1 refuses it.
relay(Port) ->
    relay(Port, <<>>).

relay(Port, Rest) ->
    receive
        {Port, {data, Data}} ->
            relay(Port, put_utf8(<<Rest/binary, Data/binary>>));
        {Port, {exit_status, Status}} ->
            Rest =:= <<>> orelse io:put_chars(?BAD_CHAR),
            Status
    end.

%% Print the UTF-8 of Data: the incomplete end that stays.
put_utf8(Data) ->
    case unicode:characters_to_binary(Data) of
        Good when is_binary(Good) ->
            io:put_chars(Good),
            <<>>;
        {incomplete, Good, Rest} ->
            io:put_chars(Good),
            Rest;
        {error, Good, <<_, Rest/binary>>} ->
            io:put_chars([Good, ?BAD_CHAR]),
            put_utf8(Rest)
    end.

%% In the child (beam.com elixir -e ":beam_com_mix.child()"). The child
%% reads no input: a question of Mix (for example "Shall I install
%% Hex?") gets the end of the input, thus "no", and the build stops with
%% the error of Mix. It does not wait for an answer that does not come.
%% The standard input of the child is the port of the builder: its end
%% stops the child (watch_input/2), so no child continues when the
%% builder stops.
child() ->
    Leader = group_leader(),
    _ = spawn(fun() -> watch_input(Leader, fun() -> erlang:halt(1) end) end),
    group_leader(no_input(Leader), self()),
    erlang:halt(status(fun() ->
                               build(os:getenv("BEAM_COM_MIX_DIR"), os:getenv("BEAM_COM_MIX_OUT"))
                       end)).

%% The exit status of Build, with the message of its error.
status(Build) ->
    try
        Build(),
        0
    catch
        error:#{'__struct__' := 'Elixir.Mix.Error', message := Message} ->
            io:format(standard_error, "beam.com: ~ts~n", [Message]),
            1;
        throw:{error, Format, Args} ->
            io:format(standard_error, "beam.com: " ++ Format ++ "~n", Args),
            1;
        Class:Reason:Stack ->
            io:format(standard_error, "beam.com: ~ts~n",
                      ['Elixir.Exception':format(Class, Reason, Stack)]),
            1
    end.

%% Read Leader until the end of the input, then Halt(). The builder
%% writes nothing to the port, so only its close (or the end of the
%% builder) ends the input.
watch_input(Leader, Halt) ->
    case io:get_line(Leader, "") of
        Line when is_list(Line); is_binary(Line) -> watch_input(Leader, Halt);
        _EofOrError -> Halt()
    end.

%% A group leader that gives each output request to Leader, and the end
%% of the input (eof) to each input request, after the output of its
%% prompt.
no_input(Leader) ->
    spawn_link(fun() -> no_input_loop(Leader) end).

no_input_loop(Leader) ->
    receive
        {io_request, From, ReplyAs, Request} ->
            From ! {io_reply, ReplyAs, io_reply(Leader, Request)},
            no_input_loop(Leader)
    end.

io_reply(Leader, {requests, Requests}) ->
    lists:foldl(fun(R, ok) -> io_reply(Leader, R);
                   (_R, Error) -> Error
                end, ok, Requests);
io_reply(Leader, Request) ->
    case input_prompt(Request) of
        none ->
            forward(Leader, Request);
        Prompt ->
            _ = forward(Leader, {put_chars, unicode, io_lib:format("~ts", [prompt(Prompt)])}),
            eof
    end.

input_prompt({get_chars, _Enc, Prompt, _N}) -> Prompt;
input_prompt({get_line, _Enc, Prompt}) -> Prompt;
input_prompt({get_until, _Enc, Prompt, _M, _F, _A}) -> Prompt;
input_prompt({get_password, _Enc}) -> "";
input_prompt(_Output) -> none.

prompt(Prompt) when is_atom(Prompt) -> atom_to_list(Prompt);
prompt(Prompt) -> Prompt.

forward(Leader, Request) ->
    Ref = make_ref(),
    Leader ! {io_request, self(), Ref, Request},
    receive
        {io_reply, Ref, Reply} -> Reply
    end.

build(Dir, Out) when is_list(Dir), is_list(Out) ->
    Config = beam_com_elixir:mix_config(Dir),
    App = proplists:get_value(app, Config),
    {ok, _} = application:ensure_all_started(mix),
    'Elixir.Mix':env(list_to_atom(os:getenv("MIX_ENV"))),
    'Elixir.Mix.Local':append_archives(),
    'Elixir.Mix.Local':append_paths(),
    git_scm(os:getenv("BEAM_COM_GIT"), os:find_executable("git")),
    Releases = releases(App, proplists:get_value(releases, Config, []), Out),
    %% The priv directory of beam_com now: compile removes beam_com from
    %% the code path.
    Priv = beam_com_make:priv(),
    %% The precompiled NIFs of each platform, or of the computer only
    %% (release/2). Compile removes beam_com from the code path, so the
    %% modules of platform_builds/0 are loaded now.
    beam_com_rustler:platforms(case os:getenv("BEAM_COM_NIF_PLATFORMS") of
                                   "host" -> host;
                                   _ -> all
                               end),
    {module, _} = code:ensure_loaded(beam_com_elixir),
    'Elixir.Mix.Project':in_project(App, unicode:characters_to_binary(Dir),
                                    [{releases, Releases}],
                                    fun(_Module) ->
                                            steps(Config, fun run/2, fun hex/0,
                                                  fun() -> windows_assets(os:type(), Config) end,
                                                  fun() ->
                                                          nif_files(Priv),
                                                          platform_builds()
                                                  end)
                                    end).

%% The git client of beam.com (beam_com_git_scm) gets the git deps of an
%% https or SSH URL when PATH has no git, or with BEAM_COM_GIT=client. It
%% comes before Mix.SCM.Git, which gets the other git deps. The start of
%% Mix in the child already added it (started/0). This adds the line.
git_scm(Env, Git) ->
    case {Env, Git} of
        {"client", _} ->
            ok;
        {_, false} ->
            io:format("beam.com: no git program: the git deps of an https or SSH URL come "
                      "with the git client of beam.com~n");
        _ ->
            ok
    end,
    started(Env, Git).

%% After each start of Mix ("beam.com mix", Mix.install, the child of the
%% Mix build), the call of patches/elixir/0005: the git client of beam.com
%% gets the git deps of an https or SSH URL when PATH has no git, or with
%% BEAM_COM_GIT=client, as in the Mix build. No line: the output of a
%% task such as "mix run -e" stays the same. A tool of Elixir must start
%% also when this fails.
started() ->
    try
        started(os:getenv("BEAM_COM_GIT"), os:find_executable("git"))
    catch
        Class:Reason ->
            io:format(standard_error, "beam.com: the git client of beam.com is not available "
                      "to Mix: ~p~n", [{Class, Reason}])
    end,
    ok.

%% Env: the value of BEAM_COM_GIT. Git: the path of the git program, or
%% false. Mix removes the code path of beam_com before a compile, so the
%% modules of the source are loaded now.
started(Env, Git) ->
    case git_client(Env, Git) of
        true ->
            {module, _} = code:ensure_loaded(beam_com_git_scm),
            {module, _} = code:ensure_loaded(beam_com_git_ssh),
            {module, _} = code:ensure_loaded(beam_com_git),
            'Elixir.Mix.SCM':prepend(beam_com_git_scm);
        false ->
            ok
    end.

git_client("client", _Git) -> true;
git_client(_Env, Git) -> Git =:= false.

%% The steps of "mix setup" and of a deploy: the config, the deps, the
%% code, the assets (when the project has the alias assets.deploy), and
%% the release.
%% Run(Task, Args) runs a Mix task, Hex() installs Hex, Assets() chooses
%% the asset programs (windows_assets/2), and NifFiles() puts the NIF
%% files of beam.com into the priv directories of the deps (nif_files/1).
steps(Config, Run, Hex, Assets, NifFiles) ->
    Run("loadconfig", []),
    hex_deps(Config) andalso Hex(),
    %% deps.get also installs rebar3 for a dep that rebar3 builds.
    Run("deps.get", []),
    %% Before compile: compile removes the code paths of the
    %% applications that are not deps (beam_com_hex, inets).
    Assets(),
    Run("compile", []),
    %% After compile, which makes the directories of the deps. Before
    %% assets.deploy, which can use a NIF, and before the release, which
    %% copies the priv directories.
    NifFiles(),
    has_alias(Config, 'assets.deploy') andalso Run("assets.deploy", []),
    Run("release", ["--overwrite", "--quiet"]).

%% The NIF files of beam.com (priv/nifs/APP-VSN of beam_com, in Priv),
%% for each dep of the source and the version of a directory
%% (beam_com_make:match_nifs/2): the files go into the priv directory of
%% the dep in the build path of Mix, so the release has them. The
%% builder of a plain Mix project does the same for the Hex deps
%% (beam_com_build). The hooks of make and Rustler (beam_com_make,
%% beam_com_rustler) copy them for a Hex package with a NIF to compile.
%% This step is also for a package with no compile step for its NIF, and
%% for a git dep, such as tailwind.com, whose module loads
%% priv/native/libtailwind_nif.
nif_files(Priv) ->
    Build = unicode:characters_to_list('Elixir.Mix.Project':build_path()),
    write_nif_files(Priv, deps(Build, 'Elixir.Mix.Dep.Lock':read()), Build).

%% A release for each platform: the builds of the other platforms of the
%% precompiled NIF of each dep of elixir_make with a precompiler
%% (beam_com_elixir:platform_builds/3), in the priv directory of the dep
%% in the build path, so the release has them. A crate of
%% rustler_precompiled gets them while it compiles (beam_com_rustler:
%% platforms/1).
platform_builds() ->
    case beam_com_rustler:all_platforms() of
        true ->
            Build = unicode:characters_to_list('Elixir.Mix.Project':build_path()),
            Deps = unicode:characters_to_list('Elixir.Mix.Project':deps_path()),
            [beam_com_elixir:platform_builds(App, Dir,
                                             filename:join([Build, "lib", atom_to_list(App), "priv"]))
             || {App, _Vsn} <- build_apps(Build),
                Dir <- [filename:join(Deps, atom_to_list(App))],
                filelib:is_regular(filename:join(Dir, "mix.exs"))],
            ok;
        false ->
            ok
    end.

%% The deps of the build path Build with the NIF files of beam.com in
%% mind: [{App, Vsn, Source}], with the version of the .app file in
%% Build/lib/APP/ebin and the source of the lock entry of the dep (a map
%% of Mix.Dep.Lock.read/0): {hex, PACKAGE} for a package of hex.pm, {git,
%% URL, Commit, Opts}, or other (a path dep, a dep of another Hex
%% repository).
deps(Build, Lock) ->
    [{App, Vsn, lock_source(maps:get(App, Lock, none))}
     || {App, Vsn} <- build_apps(Build)].

build_apps(Build) ->
    Lib = filename:join(Build, "lib"),
    case file:list_dir(Lib) of
        {ok, Names} ->
            [{App, Vsn} || N <- lists:sort(Names),
                           {ok, [{application, App, Props}]}
                               <- [file:consult(filename:join([Lib, N, "ebin", N ++ ".app"]))],
                           atom_to_list(App) =:= N,
                           Vsn <- [proplists:get_value(vsn, Props)], is_list(Vsn)];
        {error, _} ->
            []
    end.

%% A lock entry of Hex: {hex, Package, Vsn, Checksum, Managers, Deps,
%% Repo, OuterChecksum}. An older entry has no Repo: hex.pm.
lock_source(Entry) when is_tuple(Entry), tuple_size(Entry) >= 3, element(1, Entry) =:= hex,
                        is_atom(element(2, Entry)) ->
    Package = {hex, atom_to_list(element(2, Entry))},
    case tuple_size(Entry) >= 7 of
        false -> Package;
        true when element(7, Entry) =:= <<"hexpm">> -> Package;
        true -> other
    end;
lock_source({git, Url, Commit, Opts}) when is_binary(Url), is_binary(Commit), is_list(Opts) ->
    {git, unicode:characters_to_list(Url), unicode:characters_to_list(Commit),
     [{K, if is_binary(V) -> unicode:characters_to_list(V); true -> V end} || {K, V} <- Opts]};
lock_source(_) ->
    other.

%% The start of a tool of Elixir (beam_com_make:force_build/0): this
%% module stays loaded, also when Mix removes the code path of beam_com
%% before a compile, and the priv directory of beam_com is kept for
%% compiled/0. Thus the call of patches/elixir/0004 finds compiled/0.
%% rebar_config/2 needs the packages with a linked NIF: esqlite has its
%% application in beam.com.
start_hook(Priv) ->
    persistent_term:put({?MODULE, priv}, Priv),
    persistent_term:put({?MODULE, linked}, linked_apps()),
    persistent_term:put({?MODULE, code_path}, code:get_path()),
    [{module, M} = code:ensure_loaded(M)
     || M <- [?MODULE, beam_com, beam_com_cc, beam_com_cc_make, beam_com_cxx, beam_com_make,
             beam_com_elixir, beam_com_rustler, beam_com_wasm, beam_com_build]],
    ok.

%% Runs Fun with the code path of the start of the tool. Mix removes each
%% application that the project does not need, for example ssl, and
%% beam_com_cxx needs it for a download.
with_code_path(Fun) ->
    New = persistent_term:get({?MODULE, code_path}, []) -- code:get_path(),
    ok = code:add_pathsz(New),
    try Fun()
    after [code:del_path(Dir) || Dir <- New]
    end.

%% The packages whose NIF is linked into beam.com.
linked() ->
    case persistent_term:get({?MODULE, linked}, undefined) of
        undefined -> linked_apps();
        Apps -> Apps
    end.

linked_apps() ->
    [esqlite || is_list(code:lib_dir(esqlite))]
        ++ [App || {App, _Vsn} <- beam_com_make:linked_nifs()].

%% After each compile of Mix that has no error ("beam.com mix compile",
%% "beam.com mix test", "beam.com mix release"), the call of
%% patches/elixir/0004: the NIF files of beam.com go into the priv
%% directories of the deps of the project, as in the Mix build
%% (nif_files/1). Thus dev, the tests and a release of Mix get the files
%% of the beam.com that runs Mix. Nothing with BEAM_COM_NIF_FILES=0. The
%% files go into the build path only: mix.exs, mix.lock and deps/ do not
%% change. No files for the compile of a dep (Mix compiles each dep as a
%% project). After it, the module Rustler is again the one of beam.com:
%% the dep can be the package rustler (beam_com_rustler:own_rustler/0).
compiled() ->
    compiled(os:getenv("BEAM_COM_NIF_FILES"),
             text('Elixir.Mix.Project':project_file()),
             text('Elixir.Mix.Project':deps_path()),
             fun() ->
                     Priv = persistent_term:get({?MODULE, priv}, beam_com_make:priv()),
                     Build = unicode:characters_to_list('Elixir.Mix.Project':build_path()),
                     write_nif_files(Priv, deps(Build, 'Elixir.Mix.Dep.Lock':read()), Build),
                     c_code(Build)
             end).

%% The C code of the deps and of the project (beam_com_cc): the libraries
%% go into the priv directory of each application in the build path, where
%% the plugin pc of rebar3 puts them too. Mix compiles a dep of rebar3 in
%% rebar_config/2, so the project can call its NIF when it compiles.
c_code(Build) ->
    App = proplists:get_value(app, 'Elixir.Mix.Project':config()),
    {ok, Cwd} = file:get_cwd(),
    [c_dep(A, #{dep => true, again => true}) || {A, _Vsn} <- build_apps(Build), A =/= App],
    is_atom(App) andalso App =/= undefined andalso App =/= nil andalso
        beam_com_cc:write(App, Cwd, c_priv(App), #{}),
    ok.

%% The source of the dep App: deps/APP, or the directory of a path dep.
%% none: App is not a dep of the project.
c_dep(App, Options) ->
    case 'Elixir.Mix.Project':deps_paths() of
        #{App := Path} ->
            beam_com_cc:write(App, unicode:characters_to_list(Path), c_priv(App), Options);
        _ ->
            none
    end.

c_priv(App) ->
    filename:join([unicode:characters_to_list('Elixir.Mix.Project':build_path()), "lib",
                   atom_to_list(App), "priv"]).

%% The compilers of the project or the dep that Mix compiles, the call of
%% patches/elixir/0007. mix.exs of a package such as siphash has its own
%% compiler, a task that runs make. The task runs in a copy with the tools
%% of beam.com (beam_com_cc_make), and Mix does not run it. Mix runs a task
%% that makes no library, and one that does not work with the tools of
%% beam.com: it can use the tools of the computer.
compilers(Compilers) ->
    File = text('Elixir.Mix.Project':project_file()),
    case os:getenv("BEAM_COM_CC") =/= "0" andalso is_list(File)
        andalso beam_com_elixir:has_c_makefile(filename:dirname(File))
        andalso beam_com_elixir:own_compilers(File, Compilers) of
        [_ | _] = Own ->
            App = proplists:get_value(app, 'Elixir.Mix.Project':config()),
            What = #{root => filename:dirname(File), mix => beam_com_elixir:own_tasks(Own)},
            Path = unicode:characters_to_list('Elixir.Mix.Project':app_path()),
            Priv = filename:join(Path, "priv"),
            case lists:member(App, linked()) orelse beam_com_cc:make(App, What, Priv) of
                none ->
                    Compilers;
                {error, Why} ->
                    io:format(standard_error,
                              "beam.com: warning: the tools of beam.com did not compile the C code "
                              "of ~ts, so its own compiler runs: ~ts~n", [App, Why]),
                    Compilers;
                _ ->
                    Compilers -- Own
            end;
        _ ->
            Compilers
    end.

compiled(Env, ProjectFile, DepsPath, Write) ->
    case dependency(ProjectFile, DepsPath) of
        true ->
            beam_com_rustler:own_rustler();
        false when Env =:= "0" ->
            ok;
        false ->
            _ = Write(),
            ok
    end.

%% The config of the dep App that Mix gives to rebar3, the call of
%% patches/elixir/0006. The NIF of a package such as esqlite is linked
%% into beam.com, and the plugin pc compiles it with a compiler of C. For
%% such a package, the config has no pc. The same for C code that
%% beam.com compiles itself (beam_com_cc:can_build/1, c_code/1).
rebar_config(App, Config) ->
    Linked = lists:member(App, persistent_term:get({?MODULE, linked}, [])),
    case Linked orelse beam_com_cc:can_build(Config) of
        true ->
            no_pc_config(Config);
        false ->
            Config;
        How ->
            Status = c_dep(App, #{dep => true, config => Config}),
            %% The Makefile did not work with the tools of beam.com: the
            %% make of the computer runs, when there is one.
            case Status of
                error when How =:= make ->
                    case os:find_executable("make") of
                        false -> no_pc_config(Config);
                        _ -> Config
                    end;
                none ->
                    Config;
                _ ->
                    no_pc_config(Config)
            end
    end.

no_pc_config(Config) -> lists:append([no_pc(Entry) || Entry <- Config]).

no_pc({plugins, Plugins}) when is_list(Plugins) ->
    [{plugins, [P || P <- Plugins, P =/= pc, not (is_tuple(P) andalso element(1, P) =:= pc)]}];
no_pc({provider_hooks, Hooks}) when is_list(Hooks) ->
    [{provider_hooks, [{When, [H || H <- L, not is_pc_hook(H)]} || {When, L} <- Hooks]}];
no_pc({Key, Hooks}) when (Key =:= pre_hooks orelse Key =:= post_hooks), is_list(Hooks) ->
    [{Key, [H || H <- Hooks, not is_make_hook(H)]}];
no_pc({port_specs, _}) ->
    [];
no_pc({port_env, _}) ->
    [];
%% The files that rebar3 must find after the compile: not a NIF that pc
%% makes.
no_pc({artifacts, Files}) when is_list(Files) ->
    [{artifacts, [F || F <- Files, not is_nif_file(F)]}];
no_pc(Entry) ->
    [Entry].

is_nif_file("priv/" ++ File) -> lists:member(filename:extension(File), [".so", ".dll"]);
is_nif_file(_) -> false.

%% A hook that compiles or cleans the C code (beam_com_cc:make_hook/1), for
%% each system: brotli has one with gmake for FreeBSD.
is_make_hook({_Regex, Provider, Command}) ->
    is_make_hook({Provider, Command});
is_make_hook(Hook) ->
    case beam_com_cc:make_hook(Hook) of
        {Provider, _} -> Provider =:= compile orelse Provider =:= clean;
        none -> false
    end.

is_pc_hook({_Provider, {pc, _}}) -> true;
is_pc_hook(_) -> false.

text(Bin) when is_binary(Bin) -> unicode:characters_to_list(Bin);
text(_) -> undefined.

%% True when the project file is in the directory of the deps: Mix
%% compiles a dep as a project of its own. A project with no file
%% (Mix.Project.project_file/0 gives nil) is not a dep.
dependency(ProjectFile, DepsPath) when is_list(ProjectFile), is_list(DepsPath) ->
    lists:prefix(filename:split(filename:absname(DepsPath)),
                 filename:split(filename:absname(ProjectFile)));
dependency(_ProjectFile, _DepsPath) ->
    false.

%% Write the NIF files of Priv for the deps Deps ([{App, Vsn, Source}])
%% into Build/lib/App/priv. A file with the same bytes stays, and a line
%% names the dep only when a file is new or changed. A dep of an
%% application with NIF files of no matching version or source gets no
%% files, and one line names the two.
%%
%% Caution: no write goes through a symbolic link. Mix makes the priv
%% directory of a dep in the build path a link to the priv directory of
%% its source (deps/APP/priv), and a write there changes the dep. Such a
%% dep gets no files, and one line tells why.
write_nif_files(Priv, Deps, Build) ->
    lists:foreach(
      fun({App, nomatch, Dirs}) ->
              {Vsn, Source} = hd([{V, S} || {A, V, S} <- Deps, A =:= App]),
              %% One line in a VM: the Mix build also writes after its
              %% compile (nif_files/1), and its compile calls compiled/0.
              Line = fun() ->
                             io:format("beam.com: the NIF files of beam.com are for ~ts, and the "
                                       "project has ~ts ~ts (~ts): no NIF files~n",
                                       [lists:join(", ", [[atom_to_list(App), " ", V, " (",
                                                           beam_com_make:source_text(S), ")"]
                                                          || {V, S} <- Dirs]),
                                        atom_to_list(App), Vsn, dep_text(Source)])
                     end,
              once({App, Vsn, Source}, Line);
         ({App, DirVsn, Files}) ->
              Name = atom_to_list(App),
              Lib = filename:join(Build, "lib"),
              Rel = fun(F) -> filename:join([Name, "priv", F]) end,
              %% A file with the bytes of beam.com is done: the hook of
              %% make (beam_com_make) writes the objects of a package
              %% such as vix there when it compiles.
              New = [{F, D} || {F, D} <- Files,
                               file:read_file(filename:join(Lib, Rel(F))) =/= {ok, D}],
              case [F || {F, _} <- New, beam_com_make:has_link(Lib, Rel(F))] of
                  [] when New =:= [] ->
                      ok;
                  [] ->
                      [write(filename:join(Lib, Rel(F)), D) || {F, D} <- New],
                      io:format("beam.com: the NIF files of ~ts ~ts (~b) in its priv "
                                "directory~n", [Name, DirVsn, length(Files)]);
                  _ ->
                      once({link, App, Build},
                           fun() ->
                                   io:format("beam.com: the priv directory of ~ts in ~ts has "
                                             "a symbolic link: no NIF files (a write there "
                                             "changes the dep)~n", [Name, Build])
                           end)
              end
      end,
      beam_com_make:match_nifs(Priv, Deps)).

%% Fun() one time in a VM for Key.
once(Key, Fun) ->
    case persistent_term:get({?MODULE, once, Key}, false) of
        true ->
            ok;
        false ->
            persistent_term:put({?MODULE, once, Key}, true),
            Fun()
    end.

dep_text({hex, Package}) -> ["hex ", Package];
dep_text({git, Url, Commit, _Opts}) -> ["git ", Url, " ", string:slice(Commit, 0, 12)];
dep_text(other) -> "not of hex.pm or git".

write(Path, Data) ->
    ok = filelib:ensure_dir(Path),
    ok = file:write_file(Path, Data).

%% On Windows, os:type() is {unix, windows}, so the Hex packages
%% tailwind and esbuild choose their programs for Linux. For a package
%% that the project does not configure, use the program for Windows:
%% tailwind gets the path of tailwindcss-windows-x64.exe of its version,
%% and esbuild gets the path of esbuild.exe from npm, because esbuild
%% has no setting for the target. A tailwind with no version in the
%% config gets the target "windows-x64.exe", and it downloads that
%% program itself. The target is not sufficient in the aarch64 half on
%% Windows on ARM64: tailwind 0.5 also asks for the target of the
%% system, and it refuses the architecture aarch64 with the system
%% windows. Windows on ARM64 runs these x64 programs under its
%% emulation. Cosmopolitan runs only x86-64 programs on Windows on
%% x86-64. Only the step assets.deploy runs
%% these programs: with no such alias, or with a dep that is not in the
%% environment of Mix, nothing changes, and nothing is downloaded.
windows_assets({_, windows}, Config) ->
    case has_alias(Config, 'assets.deploy') of
        true ->
            Get = fun(App, Key) -> application:get_env(App, Key, undefined) end,
            Env = 'Elixir.Mix':env(),
            Deps = [Name || {Name, Opts} <- dep_opts(proplists:get_value(deps, Config, [])),
                            in_env(Opts, Env)],
            lists:foreach(fun windows_asset/1, asset_tools(Get, Deps));
        false ->
            ok
    end;
windows_assets(_Os, _Config) ->
    ok.

windows_asset(tailwind) ->
    case tailwind_version(application:get_all_env(tailwind)) of
        {ok, Version} ->
            Http = fun(Method, Url, Headers, Body, Max) ->
                           beam_com_hex:http(Method, Url, Headers, Body, Max,
                                             #{timeout => ?TAILWIND_TIMEOUT})
                   end,
            Path = tailwind_exe(Version, filename:absname("_build"), Http),
            io:format("beam.com: tailwind for Windows: ~ts~n", [Path]),
            set_env(tailwind, path, unicode:characters_to_binary(Path));
        none ->
            io:format("beam.com: tailwind for Windows (target windows-x64.exe)~n"),
            set_env(tailwind, target, <<"windows-x64.exe">>)
    end;
windows_asset(esbuild) ->
    Version = unicode:characters_to_list(application:get_env(esbuild, version, <<>>)),
    Path = esbuild_exe(Version, filename:absname("_build"), fun beam_com_hex:http/5),
    io:format("beam.com: esbuild for Windows: ~ts~n", [Path]),
    set_env(esbuild, path, unicode:characters_to_binary(Path)).

set_env(App, Key, Value) ->
    application:set_env(App, Key, Value, [{persistent, true}]).

%% The deps of mix.exs (Deps) that get a program for Windows: tailwind
%% with no target and no path in its config (Get), and esbuild with a
%% version and no path.
asset_tools(Get, Deps) ->
    [tailwind || lists:member(tailwind, Deps), Get(tailwind, target) =:= undefined,
                 Get(tailwind, path) =:= undefined]
        ++ [esbuild || lists:member(esbuild, Deps), Get(esbuild, path) =:= undefined,
                       Get(esbuild, version) =/= undefined].

%% The esbuild.exe of the npm package for Windows x64 of esbuild, at
%% Dir/esbuild-win32-x64-VERSION.exe: the path. A second build uses the
%% file again. Http: the function of beam_com_hex:http/5. The checks are
%% the checks of Esbuild.NpmRegistry.fetch_package!/2 of the Hex package
%% esbuild (0.8.0 and later), and some more (see esbuild_package/3).
esbuild_exe(Version, Dir, Http) ->
    esbuild_exe(Version, Dir, Http, #{keys => npm_keys(), unpacked => ?ESBUILD_UNPACKED}).

esbuild_exe(Version, Dir, Http, Limits) ->
    Path = filename:join(Dir, "esbuild-win32-x64-" ++ Version ++ ".exe"),
    filelib:is_regular(Path) orelse write_exe(Path, esbuild_package(Version, Http, Limits)),
    Path.

%% The version of the config of tailwind (Env, its application env):
%% {ok, Version}, or none when the config has no version, or when a
%% profile has its own version. One path is for one version.
tailwind_version(Env) ->
    Profiles = [P || {_, P} <- Env, is_list(P), lists:all(fun is_tuple/1, P),
                     lists:keymember(version, 1, P)],
    Version = try unicode:characters_to_list(proplists:get_value(version, Env, ""))
              catch error:_ -> error
              end,
    case Profiles =:= [] andalso is_list(Version) andalso Version =/= [] andalso
         lists:all(fun version_char/1, Version) of
        true -> {ok, Version};
        false -> none
    end.

%% A character of a version in a URL and in a file name.
version_char(C) ->
    (C >= $0 andalso C =< $9) orelse (C >= $a andalso C =< $z) orelse lists:member(C, ".-+").

%% The program tailwindcss-windows-x64.exe of the release Version of
%% tailwindcss, at Dir/tailwind-windows-x64-VERSION.exe: the path. This
%% is the name and the URL of the Hex package tailwind, so a second
%% build, or tailwind itself, uses the file again. Http: a function as
%% beam_com_hex:http/5. The Hex package checks only TLS, and so does
%% this function.
tailwind_exe(Version, Dir, Http) ->
    Path = filename:join(Dir, "tailwind-windows-x64-" ++ Version ++ ".exe"),
    filelib:is_regular(Path) orelse
        begin
            Url = ?TAILWIND ++ Version ++ "/tailwindcss-windows-x64.exe",
            Exe = Http(get, Url, [], none, ?TAILWIND_MAX),
            case Exe of
                <<"MZ", _/binary>> -> write_exe(Path, Exe);
                _ -> throw({error, "~ts: not a program of Windows", [Url]})
            end
        end,
    Path.

%% The npm package of esbuild for Windows x64: @esbuild/win32-x64 since
%% esbuild 0.16.0, else esbuild-windows-64.
esbuild_name(Version) ->
    Legacy = try
                 [Major, Minor | _] = [list_to_integer(P) || P <- string:split(Version, ".", all)],
                 {Major, Minor} < {0, 16}
             catch
                 error:_ -> false
             end,
    case Legacy of
        true -> "esbuild-windows-64";
        false -> "@esbuild/win32-x64"
    end.

%% esbuild.exe of the package. The metadata of the version on npm gives
%% the integrity (the SHA-512 of the tarball) and the signatures of npm
%% over "ID:INTEGRITY". The signature must be valid for a key of
%% npm_keys/0, the ID must be the package and the version, and the
%% tarball must have the SHA-512 of the integrity. Thus TLS is not the
%% only check of the bytes. The tarball has at most ?ESBUILD_MAX bytes,
%% and at most Unpacked bytes without compression: erl_tar keeps all
%% the data in memory.
esbuild_package(Version, Http, #{keys := Keys, unpacked := Unpacked}) ->
    Name = esbuild_name(Version),
    Url = ?NPM ++ "/" ++ Name ++ "/" ++ Version,
    Meta = try json:decode(Http(get, Url, [], none, ?NPM_META_MAX))
           catch error:_ -> throw({error, "~ts: the metadata is not JSON", [Url]})
           end,
    {Id, Integrity, Signatures, TarUrl} =
        case Meta of
            #{<<"_id">> := I, <<"dist">> := #{<<"integrity">> := In, <<"signatures">> := S,
                                             <<"tarball">> := <<"https://", _/binary>> = T}}
              when is_binary(I), is_binary(In), is_list(S) ->
                {I, In, S, binary_to_list(T)};
            _ ->
                throw({error, "~ts: the metadata has no _id, integrity, signatures "
                       "or https tarball", [Url]})
        end,
    Id =:= unicode:characters_to_binary(Name ++ "@" ++ Version) orelse
        throw({error, "~ts: the metadata is for ~ts", [Url, Id]}),
    verify_npm(Url, <<Id/binary, ":", Integrity/binary>>, Signatures, Keys),
    Sum = case Integrity of
              <<"sha512-", Base64/binary>> ->
                  try base64:decode(Base64)
                  catch error:_ -> throw({error, "~ts: a bad integrity: ~ts", [Url, Integrity]})
                  end;
              _ ->
                  throw({error, "~ts: the integrity is not sha512: ~ts", [Url, Integrity]})
          end,
    Tgz = Http(get, TarUrl, [], none, ?ESBUILD_MAX),
    crypto:hash(sha512, Tgz) =:= Sum orelse
        throw({error, "~ts: the SHA-512 of the tarball is not the signed integrity", [TarUrl]}),
    case erl_tar:extract({binary, gunzip(TarUrl, Tgz, Unpacked)},
                         [memory, {files, ["package/esbuild.exe"]}]) of
        {ok, [{_, Data}]} -> Data;
        _ -> throw({error, "~ts: no package/esbuild.exe", [TarUrl]})
    end.

%% A signature of npm over Message, with a key of Keys: ok, else a throw.
verify_npm(Url, Message, Signatures, Keys) ->
    Known = [{maps:get(K, Keys), Sig} || #{<<"keyid">> := K, <<"sig">> := Sig} <- Signatures,
                                         is_map_key(K, Keys), is_binary(Sig)],
    Known =/= [] orelse
        throw({error, "~ts: no signature of a known key of npm", [Url]}),
    lists:any(fun({Key, Sig}) ->
                      try public_key:verify(Message, sha256, base64:decode(Sig), Key)
                      catch _:_ -> false
                      end
              end, Known) orelse
        throw({error, "~ts: the signature of npm is not valid", [Url]}),
    ok.

%% The data of a gzip file, with at most Max bytes.
gunzip(Url, Data, Max) ->
    Z = zlib:open(),
    try
        ok = zlib:inflateInit(Z, 31),
        inflate(Z, Data, Url, Max, 0, [])
    catch
        error:_ -> throw({error, "~ts: not a gzip file", [Url]})
    after
        zlib:close(Z)
    end.

inflate(Z, Data, Url, Max, Size, Parts) ->
    {Status, Part} = zlib:safeInflate(Z, Data),
    Size1 = Size + iolist_size(Part),
    Size1 =< Max orelse
        throw({error, "~ts: the tarball has more than ~b bytes without compression", [Url, Max]}),
    case Status of
        continue -> inflate(Z, <<>>, Url, Max, Size1, [Part | Parts]);
        finished -> iolist_to_binary(lists:reverse([Part | Parts]))
    end.

%% Write the program at Path: a new file, then a rename.
write_exe(Path, Exe) ->
    Temp = Path ++ ".new",
    Check = fun(ok, _File) -> ok;
               ({error, Reason}, File) ->
                    throw({error, "~ts: ~ts", [File, file:format_error(Reason)]})
            end,
    Check(filelib:ensure_dir(Path), filename:dirname(Path)),
    Check(file:write_file(Temp, Exe), Temp),
    Check(file:change_mode(Temp, 8#755), Temp),
    Check(file:rename(Temp, Path), Path).

%% The public keys of the npm registry, by key id. The source:
%% https://registry.npmjs.org/-/npm/v1/keys, the same keys as @public_keys
%% in lib/esbuild/npm_registry.ex of the Hex package esbuild. When npm
%% adds a key, add it here from that URL: the key id, and the key in PEM.
npm_keys() ->
    maps:from_list(
      [{Id, public_key:pem_entry_decode(hd(public_key:pem_decode(Pem)))}
       || {Id, Pem} <- [{<<"SHA256:jl3bwswu80PjjokCgh0o2w5c2U4LhQAE57gj9cz1kzA">>,
                         <<"-----BEGIN PUBLIC KEY-----\n"
                           "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE1Olb3zMAFFxXKHiIkQO5cJ3Yhl5i\n"
                           "6UPp+IhuteBJbuHcA5UogKo0EWtlWwW6KSaKoTNEYL7JlCQiVnkhBktUgg==\n"
                           "-----END PUBLIC KEY-----\n">>},
                        {<<"SHA256:DhQ8wR5APBvFHLF/+Tc+AYvPOdTpcIDqOhxsBHRwC7U">>,
                         <<"-----BEGIN PUBLIC KEY-----\n"
                           "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEY6Ya7W++7aUPzvMTrezH6Ycx3c+H\n"
                           "OKYCcNGybJZSCJq/fd7Qa8uuAKtdIkUQtQiEKERhAmE5lMMJhP8OkDOa2g==\n"
                           "-----END PUBLIC KEY-----\n">>}]]).

run(Task, Args) ->
    'Elixir.Mix.Task':run(list_to_binary(Task), [list_to_binary(A) || A <- Args]),
    ok.

%% Hex, as "mix local.hex" installs it, when the project has a dep and
%% no Hex is loaded (a custom build can have Hex in the zip). deps.get
%% gets the deps of each environment, and a git or path dep can have
%% Hex deps too.
hex() ->
    case 'Elixir.Code':'ensure_loaded?'('Elixir.Hex') of
        true ->
            ok;
        false ->
            io:format("beam.com: the deps need Hex: mix local.hex~n"),
            'Elixir.Mix.Hex':'ensure_installed?'(true) orelse
                throw({error, "Hex is not installed", []}),
            'Elixir.Mix.Hex':start()
    end.

%% The releases of mix.exs (or the default release, with the name of
%% the application), each with include_erts: false and its directory in
%% Out.
releases(App, [], Out) ->
    releases(App, [{App, []}], Out);
releases(_App, Releases, Out) ->
    [{Name, release_opts(Name, Opts, Out)} || {Name, Opts} <- Releases].

%% Mix also takes a function of arity 0 that gives the options: the
%% result is a function too, and Mix calls it when it makes the release.
release_opts(Name, Fun, Out) when is_function(Fun, 0) ->
    fun() -> release_opts(Name, Fun(), Out) end;
release_opts(Name, Opts, Out) ->
    lists:keystore(path, 1,
                   lists:keystore(include_erts, 1, Opts, {include_erts, false}),
                   {path, unicode:characters_to_binary(filename:join(Out, atom_to_list(Name)))}).

%% A dep that can need Hex: each dep.
hex_deps(Config) ->
    proplists:get_value(deps, Config, []) =/= [].

has_alias(Config, Name) ->
    proplists:is_defined(Name, proplists:get_value(aliases, Config, [])).

%% The deps of mix.exs as {Name, Opts}. Another form is not a dep of
%% Mix: the error comes from Mix, or from beam_com_elixir:mix_dep/1.
dep_opts(Deps) ->
    lists:append([case D of
                      {Name, Opts} when is_atom(Name), is_list(Opts) -> [{Name, Opts}];
                      {Name, _Req} when is_atom(Name) -> [{Name, []}];
                      {Name, _Req, Opts} when is_atom(Name), is_list(Opts) -> [{Name, Opts}];
                      _ -> []
                  end || D <- Deps]).

in_prod(Opts) ->
    in_env(Opts, prod).

in_env(Opts, Env) ->
    case proplists:get_value(only, Opts, Env) of
        Only when is_list(Only) -> lists:member(Env, Only);
        Only -> Only =:= Env
    end.

%% A Hex package of an organization, or of a repository other than
%% hex.pm.
other_repo(Opts) ->
    proplists:is_defined(organization, Opts)
        orelse lists:member(proplists:get_value(repo, Opts, <<"hexpm">>), [<<"hexpm">>, "hexpm"])
        =:= false.

%% The entries of mix.lock in Dir of a Hex repository other than hex.pm
%% (the element 7 of an entry, for example "hexpm:acme"). A lock that
%% Mix cannot read gives [], and the build gives the error.
lock_repos(Dir) ->
    try
        {ok, Text} = file:read_file(filename:join(Dir, "mix.lock")),
        {ok, Quoted} = 'Elixir.Code':string_to_quoted(Text, [{emit_warnings, false}]),
        {Map, _} = 'Elixir.Code':eval_quoted(Quoted, []),
        [case Name of
             _ when is_atom(Name) -> Name;
             _ -> binary_to_atom(Name)
         end || Name := Entry <- Map, is_tuple(Entry), tuple_size(Entry) >= 7,
                element(1, Entry) =:= hex, not lists:member(element(7, Entry), [<<"hexpm">>, nil])]
    catch
        _:_ -> []
    end.

not_hex(Opts) ->
    lists:any(fun(K) -> proplists:is_defined(K, Opts) end, [git, github, path, in_umbrella]).
