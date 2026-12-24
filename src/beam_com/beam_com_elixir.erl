%% Elixir for "beam.com build": one Elixir file with main/1, and Mix
%% projects (mix.exs), with the Elixir compiler in the zip of beam.com.
%%
%% - A one-file program: a .ex or .exs file with modules; one of them
%%   exports main/1, which gets the arguments as binaries.
%% - A Mix project: mix.exs is read with Mix (the project and the
%%   application of the MixProject module), in the :prod environment.
%%   The Erlang files of erlc_paths (src) and the Elixir files of
%%   elixirc_paths (lib) are compiled; config/config.exs becomes
%%   sys.config (Config.Reader).
-module(beam_com_elixir).

-export([available/0, script/1, is_mix/1, mix_project/1, mix_config/1, in_project/2,
         compile/3, sys_config/1, precompiled_nif/2, platform_builds/3, make_config/1,
         own_compilers/2, own_tasks/1, has_c_makefile/1, in_dir/2]).

-ifdef(TEST).
-export([mix_deps/1]).
-endif.

%% The Elixir compiler is in the zip.
available() ->
    code:which('Elixir.Kernel.ParallelCompiler') =/= non_existing.

start(Apps) ->
    available() orelse
        throw({error, "Elixir is not in this ~ts (built with ELIXIR=0)", [beam_com:name()]}),
    case application:ensure_all_started(Apps) of
        {ok, _} -> ok;
        {error, Reason} -> throw({error, "Elixir: ~p", [Reason]})
    end.

%% Compile Elixir files into Out: [{Module, Beam}]. The code path must
%% have the modules that the files need.
compile([], _Out, _Label) ->
    [];
compile(Files, Out, Label) ->
    start([elixir]),
    %% A package with a NIF of Rust that is linked (rustler_precompiled,
    %% Rustler) loads it, and downloads nothing.
    beam_com_rustler:force_build(beam_com_make:linked_nifs()),
    ok = filelib:ensure_path(Out),
    Bins = [unicode:characters_to_binary(filename:absname(F)) || F <- Files],
    OutBin = unicode:characters_to_binary(filename:absname(Out)),
    %% As Mix: the directory of the project (Label) is the current one, for
    %% the files that the code reads when it compiles (the templates of
    %% Plug: EEx.compile_file("lib/plug/templates/...")).
    {ok, Cwd} = file:get_cwd(),
    filelib:is_dir(Label) andalso file:set_cwd(Label),
    Result = try 'Elixir.Kernel.ParallelCompiler':compile_to_path(
                   Bins, OutBin, [{return_diagnostics, true}])
             after file:set_cwd(Cwd)
             end,
    case Result of
        {ok, Modules, _Diagnostics} ->
            [{M, element(2, {ok, _} = file:read_file(
                                          filename:join(Out, atom_to_list(M) ++ ".beam")))}
             || M <- Modules];
        {error, _Errors, _Diagnostics} ->
            throw({error, "~ts: Elixir compilation failed", [Label]})
    end.

%% One Elixir file: #{name, beams, main}.
script(File) ->
    filelib:is_regular(File) orelse throw({error, "~ts: no such file", [File]}),
    Out = temp("script"),
    try
        Beams = compile([File], Out, File),
        Mains = [M || {M, Beam} <- Beams, lists:member({main, 1}, exports(Beam))],
        case Mains of
            [Main] -> #{beams => Beams, main => Main};
            [] -> throw({error, "~ts: no module exports main/1", [File]});
            _ -> throw({error, "~ts: more than one module exports main/1: ~ts",
                        [File, lists:join(", ", [name(M) || M <- Mains])]})
        end
    after
        file:del_dir_r(Out)
    end.

name(M) ->
    case atom_to_list(M) of
        "Elixir." ++ Name -> Name;
        Name -> Name
    end.

exports(Beam) ->
    {ok, {_, [{exports, Exports}]}} = beam_lib:chunks(Beam, [exports]),
    Exports.

is_mix(Dir) ->
    filelib:is_regular(filename:join(Dir, "mix.exs")).

%% Read mix.exs with Mix: #{app, version, deps, elixirc_paths,
%% erlc_paths, application}. deps are for beam_com_hex:
%% [{Name, Package, Requirement}].
mix_project(Dir) ->
    with_project(Dir, fun(File, Project) ->
                              in_dir(Dir, fun() -> mix_project(File, Project) end)
                      end).

%% The project/0 of mix.exs as it is, with the deps of each source
%% (beam_com_mix).
mix_config(Dir) ->
    with_project(Dir, fun(File, Project) ->
                              in_dir(Dir, fun() -> project_config(File, Project) end)
                      end).

project_config(File, Project) ->
    try Project:project()
    catch C:R:S ->
            throw({error, "~ts: ~ts", [File, 'Elixir.Exception':format(C, R, S)]})
    end.

%% Fun() with the Mix project of Dir on the project stack of Mix, as Mix
%% compiles a package: the code of a package can read
%% Mix.Project.config() when it compiles (rusty_csv).
in_project(Dir, Fun) ->
    with_project(Dir, fun(_File, _Project) -> Fun() end).

with_project(Dir, Fun) ->
    start([mix]),
    'Elixir.Mix':'env'(prod),
    File = unicode:characters_to_binary(filename:absname(filename:join(Dir, "mix.exs"))),
    Old = code:all_loaded(),
    Mods = in_dir(Dir, fun() -> compile_mix_exs(File) end),
    Project = case [M || {M, _} <- Mods, erlang:function_exported(M, project, 0)] of
                  [P | _] -> P;
                  [] -> throw({error, "~ts: no Mix project", [File]})
              end,
    try
        Fun(File, Project)
    after
        %% The project module of mix.exs, and the project stack of Mix.
        %% "use Mix.Project" pushes the project. A module with project/0
        %% and no "use Mix.Project" pushes nothing: then the stack stays.
        try 'Elixir.Mix.Project':get() of
            Project -> 'Elixir.Mix.Project':pop();
            _ -> ok
        catch _:_ -> ok
        end,
        [begin code:purge(M), code:delete(M) end
         || {M, _} <- Mods, not lists:keymember(M, 1, Old)]
    end.

compile_mix_exs(File) ->
    try 'Elixir.Code':compile_file(File)
    catch Class:Reason:Stack ->
            throw({error, "~ts: ~ts", [File, 'Elixir.Exception':format(Class, Reason, Stack)]})
    end.

%% The make of the package of Dir for beam_com_cc_make, when its mix.exs
%% has the compiler elixir_make: the directory, the arguments and the
%% variables of make, as elixir_make reads them. A package can also define
%% its own compiler in mix.exs, which runs make: then the tasks of Mix to
%% run (mix). Else none.
make_config(Dir) ->
    with_project(Dir, fun(File, _Project) ->
                              in_dir(Dir, fun() -> make_config_of(File, Dir, 'Elixir.Mix.Project':config()) end)
                      end).

make_config_of(MixExs, Dir, Config) ->
    Get = fun(Key, Default) -> proplists:get_value(Key, Config, Default) end,
    Compilers = Get(compilers, []),
    case is_list(Compilers) andalso lists:member(elixir_make, Compilers) of
        true ->
            Env = case Get(make_env, #{}) of
                      F when is_function(F, 0) -> F();
                      E -> E
                  end,
            File = case Get(make_makefile, default) of
                       default -> [];
                       Makefile -> ["-f", str(Makefile)]
                   end,
            #{cwd => filename:absname(str(Get(make_cwd, ".")), filename:absname(Dir)),
              args => File ++ [str(A) || A <- Get(make_targets, []) ++ Get(make_args, [])],
              env => [{str(K), str(V)} || {K, V} <- maps:to_list(maps:from_list(pairs(Env)))]};
        false ->
            case own_compilers(MixExs, Compilers) of
                [] -> none;
                Own -> #{mix => own_tasks(Own)}
            end
    end.

own_tasks(Compilers) -> ["compile." ++ atom_to_list(C) || C <- Compilers].

%% Dir has a Makefile and C code: its own compiler of Mix can run make.
has_c_makefile(Dir) ->
    filelib:wildcard("{[Mm]akefile,GNUmakefile}", Dir) =/= []
        andalso filelib:wildcard("{c_src,src,native}/**/*.c", Dir) =/= [].

%% The compilers of :compilers whose task of Mix is in mix.exs (File).
own_compilers(File, Compilers) when is_list(Compilers) ->
    [C || C <- Compilers, is_atom(C),
          Task <- ['Elixir.Mix.Utils':command_to_module_name(atom_to_binary(C))],
          Module <- [binary_to_atom(<<"Elixir.Mix.Tasks.Compile.", Task/binary>>)],
          erlang:function_exported(Module, run, 1),
          proplists:get_value(source, Module:module_info(compile)) =:= unicode:characters_to_list(File)];
own_compilers(_File, _Compilers) ->
    [].

pairs(Env) when is_map(Env) -> maps:to_list(Env);
pairs(Env) -> Env.

str(Text) -> unicode:characters_to_list(Text).

%% The precompiled NIF of the package of Dir, as the compiler elixir_make
%% of Mix gets it: the package has make_precompiler (elixir_make 0.7 and
%% later) in its mix.exs. The builder of a plain Mix project runs no
%% compiler of Mix, so it calls the public functions of
%% ElixirMake.Artefact: the URL of the file of the current target and of
%% the NIF version, the download (or the file of the cache of
%% elixir_make), and the check of the SHA-256 of checksum.exs of the
%% package, which is in Dir. The files go into Priv, the priv directory
%% of the application. On a BSD system, the target is the target of Linux
%% (beam_com_rustler:linux_target/0). A program of -o also gets the
%% builds of the other platforms (other_builds/5). ok, none (no
%% precompiled NIF), {error, Text}, or {download, Text}: the download
%% failed, and a later one can work.
precompiled_nif(Dir, Priv) ->
    with_project(Dir, fun(_File, _Project) ->
                              in_dir(Dir, fun() -> precompiled_nif(Priv) end)
                      end).

precompiled_nif(Priv) ->
    Config = 'Elixir.Mix.Project':config(),
    case proplists:get_value(make_precompiler, Config) of
        {_Type, Precompiler} when is_atom(Precompiler), Precompiler =/= nil ->
            {ok, _} = application:ensure_all_started([inets, ssl, crypto]),
            ok = beam_com_rustler:linux_target(),
            Artefact = 'Elixir.ElixirMake.Artefact',
            Nif = list_to_binary(erlang:system_info(nif_version)),
            try Artefact:current_target_url(Config, Precompiler, Nif) of
                {ok, Target, NifToUse, Url} ->
                    case artefact(Config, Target, NifToUse, Url, Priv) of
                        ok ->
                            beam_com_rustler:all_platforms() andalso
                                try other_builds(Config, Precompiler, Target, NifToUse, Priv)
                                catch
                                    Class:Reason ->
                                        beam_com_rustler:no_build(
                                          proplists:get_value(app, Config), "the other platforms",
                                          'Elixir.Exception':format(Class, Reason))
                                end,
                            ok;
                        Error ->
                            Error
                    end;
                {error, R4} ->
                    {error, text(R4)}
            catch
                error:undef:_ ->
                    {error, <<"the elixir_make of the project has no ElixirMake.Artefact">>}
            end;
        _ ->
            none
    end.

%% The archive of Target and Nif at Url (the file of the cache of
%% elixir_make, else a download), checked with checksum.exs of the
%% package and extracted into Dir. ok, {error, Text}, or
%% {download, Text} (precompiled_nif/2).
artefact(Config, Target, Nif, Url, Dir) ->
    Artefact = 'Elixir.ElixirMake.Artefact',
    Archive = Artefact:archive_path(Config, Target, Nif),
    Got = case filelib:is_regular(Archive) of
              true -> ok;
              false ->
                  case Artefact:download(Config, Url) of
                      {ok, Data} ->
                          ok = filelib:ensure_dir(Archive),
                          file:write_file(Archive, Data);
                      {error, R} ->
                          {download, R}
                  end
          end,
    case Got of
        ok ->
            case Artefact:verify_and_decompress(Archive, unicode:characters_to_binary(Dir)) of
                ok -> ok;
                {error, R2} -> {error, text(R2)}
            end;
        {error, R3} ->
            {error, text(R3)};
        {download, R4} ->
            Text = text(R4),
            {case no_file(Text) of true -> error; false -> download end, Text}
    end.

%% Whether the server answered that it does not have the file for us: a
%% status 4xx, but not a timeout (408) or too many requests (425, 429).
%% Text is the error of the downloader of elixir_make. It has the answer
%% of httpc, for example {:ok, {{~c"HTTP/1.1", 404, ~c"Not Found"}, ...}}.
no_file(Text) ->
    re:run(Text, "HTTP/[0-9.]+[\"'], 4(?!08|25|29)[0-9][0-9],", [{capture, none}]) =:= match.

%% The child of a Mix release for each platform (beam_com_mix:
%% platform_builds/0): the builds of the other platforms of the dep App
%% (its source: Dir) into Priv, the priv directory of the dep in the
%% build path, after the compile of Mix. Nothing for a dep with no
%% precompiler of elixir_make. An error gives a warning.
platform_builds(App, Dir, Priv) ->
    try
        'Elixir.Mix.Project':in_project(
          App, unicode:characters_to_binary(Dir), [],
          fun(_Module) ->
                  Config = 'Elixir.Mix.Project':config(),
                  Compilers = proplists:get_value(compilers, Config, []),
                  case proplists:get_value(make_precompiler, Config) of
                      {_Type, Precompiler} when is_atom(Precompiler), Precompiler =/= nil,
                                                is_list(Compilers) ->
                          lists:member(elixir_make, Compilers) andalso
                              current_builds(Config, Precompiler, Priv),
                          ok;
                      _ ->
                          ok
                  end
          end)
    catch
        Class:Reason ->
            beam_com_rustler:no_build(App, "the other platforms",
                                      'Elixir.Exception':format(Class, Reason))
    end.

current_builds(Config, Precompiler, Priv) ->
    Nif = list_to_binary(erlang:system_info(nif_version)),
    case 'Elixir.ElixirMake.Artefact':current_target_url(Config, Precompiler, Nif) of
        {ok, Target, NifToUse, _Url} ->
            other_builds(Config, Precompiler, Target, NifToUse, Priv);
        {error, R} ->
            beam_com_rustler:no_build(proplists:get_value(app, Config), "the other platforms",
                                      text(R))
    end.

%% A program of -o: the builds of the package for the other platforms
%% (beam_com_rustler:other_targets/2), for the NIF version of the build of
%% the current system (Target). Each one goes into
%% Priv/beam_com-PLATFORM/: the files of a build of cc_precompiler have
%% the same names on each platform. A build that the package does not
%% have, or that fails, gives a warning: the program then cannot load the
%% NIF on that platform.
other_builds(Config, Precompiler, Target, Nif, Priv) ->
    App = proplists:get_value(app, Config),
    Urls = 'Elixir.ElixirMake.Artefact':available_target_urls(Config, Precompiler),
    Targets = [T || {{T, V}, _} <- Urls, V =:= Nif],
    [case T of
         none ->
             beam_com_rustler:no_build(App, Platform, "the package has no build for it");
         _ ->
             {_, Url} = lists:keyfind({T, Nif}, 1, Urls),
             Dir = filename:join(Priv, beam_com_rustler:platform_dir(Platform)),
             try artefact(Config, T, Nif, Url, Dir) of
                 ok -> ok;
                 {_, Text} -> beam_com_rustler:no_build(App, Platform, Text)
             catch
                 Class:Reason ->
                     beam_com_rustler:no_build(App, Platform,
                                               'Elixir.Exception':format(Class, Reason))
             end
     end || {Platform, T} <- beam_com_rustler:other_targets(
                               lists:reverse(Targets), beam_com_rustler:target_platform(Target))],
    ok.

text(R) when is_binary(R) -> R;
text(R) when is_list(R) -> unicode:characters_to_binary(R);
text(R) -> 'Elixir.Kernel':inspect(R).

%% Fun() with Dir as the current directory, as Mix.Project.in_project/4
%% runs the mix.exs of a dependency: a mix.exs can read a file of its
%% package with a relative path when it compiles, or in project/0
%% (castore reads "VERSION"). The current directory of the VM is
%% global, so only a step that uses no relative path of the caller runs
%% in it.
in_dir(Dir, Fun) ->
    {ok, Cwd} = file:get_cwd(),
    case file:set_cwd(Dir) of
        ok ->
            try Fun()
            after file:set_cwd(Cwd)
            end;
        {error, _} ->
            Fun()
    end.

mix_project(File, Project) ->
    {Config, App} =
        try {Project:project(),
             case erlang:function_exported(Project, application, 0) of
                 true -> Project:application();
                 false -> []
             end}
        catch C:R:S ->
                throw({error, "~ts: ~ts", [File, 'Elixir.Exception':format(C, R, S)]})
        end,
    Get = fun(K, D) -> proplists:get_value(K, Config, D) end,
    Name = Get(app, undefined),
    is_atom(Name) andalso Name =/= undefined orelse
        throw({error, "~ts: no :app in project/0", [File]}),
    #{app => Name,
      version => unicode:characters_to_list(Get(version, <<"0.1.0">>)),
      deps => [{N, P, R} || {N, P, R, _} <- mix_deps(Get(deps, []))],
      runtime_deps => [N || {N, _, _, true} <- mix_deps(Get(deps, []))],
      elixirc_paths => [unicode:characters_to_list(P) || P <- Get(elixirc_paths, [<<"lib">>])],
      erlc_paths => [unicode:characters_to_list(P) || P <- Get(erlc_paths, [<<"src">>])],
      erlc_options => Get(erlc_options, []),
      escript => Get(escript, []),
      application => App}.

%% The deps of mix.exs: {:name, "~> 1.0"}, {:name, "~> 1.0", opts} and
%% {:name, opts}, as [{Name, Package, Requirement, Runtime}]. Deps only
%% for :dev or :test, and optional deps, are left out (as Mix does when
%% no other package needs them); a dep with runtime: false is compiled
%% but it is not in the applications. Hex is the only source.
mix_deps(Deps) ->
    lists:append([mix_dep(D) || D <- Deps]).

mix_dep({Name, Req}) when is_atom(Name), is_binary(Req) ->
    mix_dep({Name, Req, []});
mix_dep({Name, Opts}) when is_atom(Name), is_list(Opts) ->
    mix_dep({Name, any, Opts});
mix_dep({Name, Req, Opts}) when is_atom(Name), is_list(Opts) ->
    Only = proplists:get_value(only, Opts, prod),
    InProd = Only =:= prod orelse (is_list(Only) andalso lists:member(prod, Only)),
    Other = [K || K <- [git, github, path, in_umbrella], proplists:is_defined(K, Opts)],
    %% The Hex client of the builder gets only packages of hex.pm, so a
    %% package of an organization or of another repository is an error,
    %% not a package of the same name from hex.pm.
    Repo = [K || K <- [organization, repo], proplists:is_defined(K, Opts),
                 not lists:member(proplists:get_value(K, Opts), [<<"hexpm">>, "hexpm"])],
    Optional = proplists:get_value(optional, Opts, false) =:= true,
    case {InProd andalso not Optional, Other, Repo} of
        {false, _, _} -> [];
        {true, [K | _], _} ->
            throw({error, "the dependency ~p is not a Hex package (~p; only Hex "
                   "packages are supported)", [Name, K]});
        {true, [], [K | _]} ->
            throw({error, "the dependency ~p is not a package of hex.pm (~p; only "
                   "packages of hex.pm are supported, else use --tool mix-release)", [Name, K]});
        {true, [], []} ->
            Pkg = case proplists:get_value(hex, Opts) of
                      undefined -> atom_to_binary(Name);
                      H -> atom_to_binary(H)
                  end,
            [{Name, Pkg, case Req of
                             any -> any;
                             _ -> unicode:characters_to_list(Req)
                         end, proplists:get_value(runtime, Opts, true) =/= false}]
    end;
mix_dep(Dep) ->
    throw({error, "mix.exs: a bad dependency: ~p", [Dep]}).

%% config/config.exs of a Mix project, as the terms of sys.config (none
%% when there is no file).
sys_config(Dir) ->
    File = filename:join([Dir, "config", "config.exs"]),
    case filelib:is_regular(File) of
        false -> none;
        true ->
            start([elixir]),
            Config = try 'Elixir.Config.Reader':'read!'(
                           unicode:characters_to_binary(File), [{env, prod}])
                     catch Class:Reason:Stack ->
                             throw({error, "~ts: ~ts",
                                    [File, 'Elixir.Exception':format(Class, Reason, Stack)]})
                     end,
            io_lib:format("~tp.~n", [Config])
    end.

temp(What) ->
    beam_com_build:temp_dir("ex_" ++ What).
