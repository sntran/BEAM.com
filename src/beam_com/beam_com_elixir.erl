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
         compile/3, sys_config/1, precompiled_nif/2]).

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

%% The precompiled NIF of the package of Dir, as the compiler elixir_make
%% of Mix gets it: the package has make_precompiler (elixir_make 0.7 and
%% later) in its mix.exs. The builder of a plain Mix project runs no
%% compiler of Mix, so it calls the public functions of
%% ElixirMake.Artefact: the URL of the file of the current target and of
%% the NIF version, the download (or the file of the cache of
%% elixir_make), and the check of the SHA-256 of checksum.exs of the
%% package, which is in Dir. The files go into Priv, the priv directory
%% of the application. On a BSD system, the target is the target of Linux
%% (beam_com_rustler:linux_target/0). ok, none (no precompiled NIF), or
%% {error, Text}.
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
                    Archive = Artefact:archive_path(Config, Target, NifToUse),
                    Got = case filelib:is_regular(Archive) of
                              true -> ok;
                              false ->
                                  case Artefact:download(Config, Url) of
                                      {ok, Data} ->
                                          ok = filelib:ensure_dir(Archive),
                                          file:write_file(Archive, Data);
                                      {error, R} ->
                                          {error, R}
                                  end
                          end,
                    case Got of
                        ok ->
                            case Artefact:verify_and_decompress(Archive, unicode:characters_to_binary(Priv)) of
                                ok -> ok;
                                {error, R2} -> {error, text(R2)}
                            end;
                        {error, R3} ->
                            {error, text(R3)}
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
