%% beam.com INPUT -o OUTPUT: make a new executable from Erlang source code.
%%
%% The input is one .erl file with main/1 (as for escript), or an
%% application directory (src/*.erl, src/NAME.app.src or ebin/NAME.app,
%% and optionally include/, priv/, config/sys.config and
%% config/vm.args; .yrl and .xrl files in src/, and ASN.1 files in asn1/
%% or src/). The builder compiles the code, makes an OTP release
%% with the applications that the code needs, and writes a copy of this
%% executable with the release in its zip. It needs no Erlang
%% installation: the compiler and the OTP applications are in the zip
%% of beam.com. The input can also be a release directory
%% (_build/prod/rel/NAME of "mix release", or of rebar3).
%%
%% The zip of the new file also has its edge part (.wasm/, see
%% beam_com_wasm:overlay/4), unless --no-edge: then the same file runs in
%% the WebAssembly runtime too (Workers, Deno, a web page). With --target
%% wasm32 and -o FILE.com, the new file is only a zip with the entries
%% that the WebAssembly runtime reads, and no native program.
-module(beam_com_build).

-export([run/1, missing_nifs/0, missing_nif/1, allow/2, check_target/1, split_dir/1, temp_dir/1, new_dir/2, executable/0,
         build_env/1]).

-ifdef(TEST).
-export([default_output/1, base_apps/1, base/1, script/1, app_dir/1,
         select_apps/3, app_files/1, release/5, relocate/2, with_dirs/1,
         parents/1, keep/3, nif_libs/1, slashes/2, generate/2, native/2,
         base_kind/1, check_base/2,
         tool/2, main/3, with_main/2, priv_files/1, extract/3, hash/1, platform_file/1,
         platform_apps/1, nif_platforms/1, nif_edge/1, edge_entry/1, app_names/1, deps/2, copy_priv/2,
         without_docs/3,
         with_extract/2, compile_all/2, first_names/1, mix_release/3, why/1,
         install_dep/3, elixir_make/4,
         programs/1, release_programs/2, release_extract/3, boot_extract/5,
         env_lines/2, boot_env/3, release_boot_env/5, project_boot_env/2]).
-endif.

-include_lib("kernel/include/file.hrl").

-define(ROOT, "/zip").
-define(DEFAULT_VSN, "0.1.0").
-define(WASM, "wasm32-unknown-emscripten").

%% Opts: input, apps, and optionally output. root (the zip, "/zip") and
%% exe (the path of this executable) are for the tests.
run(#{input := Input0, apps := ExtraApps} = Opts0) ->
    _ = persistent_term:erase({?MODULE, missing_nifs}),
    Wasm0 = maps:get(target, Opts0, none) =:= ?WASM,
    Wasm0 andalso maps:get(edge, Opts0, true) =:= false andalso
        throw({error, "--no-edge is for native files, not for --target wasm32", []}),
    Opts1 = edge_file(Opts0),
    check_edge_only(Opts1),
    Opts = Opts1#{build_env => build_env(Opts1)},
    Input = string:trim(slashes(Input0, os:type()), trailing, "/\\"),
    Output = slashes(maps:get(output, Opts, default_output(Input)), os:type()),
    Root = maps:get(root, Opts, ?ROOT),
    Base = base_apps(Root),
    case mix_release(Input, Output, Opts) of
        none ->
            build_dir(Input, Output, Opts, ExtraApps, Base, Root);
        {Out, Release} ->
            try build_dir(Release, Output, Opts, ExtraApps, Base, Root)
            after
                file:del_dir_r(Out)
            end
    end.

build_dir(Input, Output, Opts, ExtraApps, Base, Root) ->
    Wasm = maps:get(target, Opts, none) =:= ?WASM,
    case {Wasm, beam_com_wasm:release_dir(Input, Root)} of
        {_, false} -> build_input(Input, Output, Opts, ExtraApps, Base, Root);
        {true, Rel} -> beam_com_wasm:write(Output, Rel, Opts#{root => Root});
        {false, Rel} -> release_exe(Input, Output, Opts, Rel, Root)
    end.

%% The packages of the last build that have no NIF because a download
%% failed: a precompiled NIF (elixir_make/4), or the C++ compiler
%% (beam_com_cc). A later build can give them their NIF.
missing_nifs() ->
    persistent_term:get({?MODULE, missing_nifs}, []).

%% The package Name is one of them. In the child that makes a release of Mix
%% (beam_com_mix:release/2), the builder reads the name from a file.
missing_nif(Name) ->
    persistent_term:put({?MODULE, missing_nifs}, lists:uniq(missing_nifs() ++ [Name])),
    case os:getenv("BEAM_COM_MISSING_NIFS") of
        false -> ok;
        File -> file:write_file(File, io_lib:format("~tp.~n", [Name]), [append])
    end.

%% A Mix project that only Mix can build (beam_com_mix:reasons/1), or
%% any Mix project with --tool mix-release: Mix makes its release in a
%% new directory Out, and the build reads the release. none for the
%% other inputs, and with --tool mix or --tool rebar.
%%
%% --main, -a and the escript main_module of mix.exs are for the builder
%% of a plain Mix project: a release of Mix has its own applications and
%% no main/1. --extract-priv is for both (release_extract/3). With them, the builder of a plain Mix
%% project makes the program when the reasons are only
%% config/runtime.exs and :compilers (as before the Mix release), with
%% a warning: the program does not read config/runtime.exs. With other
%% reasons, the build stops.
%%
%% The checks of the base file and of the directory of Output come
%% before the Mix build, because the Mix build can take minutes.
mix_release(Input, Output, Opts) ->
    Mix = filelib:is_dir(Input) andalso beam_com_elixir:is_mix(Input),
    Reasons = case {Mix, maps:get(tool, Opts, auto)} of
                  {false, mix_release} ->
                      throw({error, "~ts: --tool mix-release needs a Mix project (mix.exs)",
                             [Input]});
                  {true, mix_release} -> [tool];
                  {true, auto} ->
                      case tool(Input, Opts) of
                          mix -> beam_com_mix:reasons(Input);
                          rebar -> []
                      end;
                  _ -> []
              end,
    Plain = case Reasons of
                [] -> [];
                _ -> plain_options(Input, Opts)
            end,
    case {Reasons, Plain, Reasons -- [runtime_exs, compilers]} of
        {[], _, _} ->
            none;
        {_, [_ | _], []} ->
            maps:get(quiet, Opts, false) orelse
                io:format(standard_error,
                          "~ts: warning: ~ts: only the builder of a plain Mix project reads "
                          "~ts, so the build makes no Mix release: the program does not have ~ts~n",
                          [beam_com:name(), Input, lists:join(", ", Plain), why(Reasons)]),
            none;
        {_, [_ | _], _} ->
            throw({error, "~ts: only the builder of a plain Mix project reads ~ts, and the "
                   "project needs Mix (~ts): give the applications and the start of the "
                   "program in mix.exs, as for a release of Mix",
                   [Input, lists:join(", ", Plain), why(Reasons)]});
        {_, [], _} ->
            Wasm = maps:get(target, Opts, none) =:= ?WASM,
            Wasm orelse check_base(Opts),
            OutDir = filename:dirname(filename:absname(Output)),
            Wasm orelse filelib:is_dir(OutDir) orelse
                throw({error, "~ts: no such directory", [OutDir]}),
            io:format("~ts: Mix gets the deps of ~ts and makes its release (~ts)~n",
                      [beam_com:name(), Input, why(Reasons)]),
            Out = temp_dir("mix_release"),
            {Out, beam_com_mix:release(Input, #{out => Out,
                                                nif_platforms => nif_platforms(Opts),
                                                nif_edge => nif_edge(Opts)})}
    end.

%% The options of the build (and the escript of mix.exs) that only the
%% builder of a plain Mix project reads.
plain_options(Input, Opts) ->
    Escript = proplists:get_value(escript, beam_com_elixir:mix_config(Input), []),
    ["--main" || is_map_key(main, Opts)]
        ++ ["-a" || maps:get(apps, Opts, []) =/= []]
        ++ ["the escript main_module of mix.exs"
            || is_list(Escript), proplists:get_value(main_module, Escript) =/= undefined].

why(Reasons) ->
    lists:join(", ", [case R of
                          tool -> "--tool mix-release";
                          runtime_exs -> "config/runtime.exs";
                          {deps, Deps} -> ["deps that are not Hex packages: ",
                                           lists:join(" ", [atom_to_list(D) || D <- Deps])];
                          {repo, Deps} -> ["deps of a Hex repository other than hex.pm: ",
                                           lists:join(" ", [atom_to_list(D) || D <- Deps])];
                          compilers -> "the compilers of mix.exs";
                          'assets.deploy' -> "the alias assets.deploy"
                      end || R <- Reasons]).

%% --target wasm32 with -o FILE.com: the file of a native build with only
%% its edge part (edge_only), and no native program. Another OUTPUT is the
%% directory of the runtime (beam_com_wasm:write/3).
edge_file(#{target := ?WASM, output := Output} = Opts) ->
    case lists:suffix(".com", Output) of
        true -> (maps:remove(target, Opts))#{edge_only => true};
        false -> Opts
    end;
edge_file(Opts) ->
    Opts.

%% The sandbox is for a native program.
check_edge_only(#{edge_only := true} = Opts) ->
    maps:is_key(allow, Opts) andalso
        throw({error, "--allow-* is for native files, not for --target wasm32", []}),
    ok;
check_edge_only(_Opts) ->
    ok.

build_input(Input, Output, Opts, ExtraApps, Base, Root) ->
    DepsLib = temp_dir("deps"),
    %% The precompiled NIFs of the packages: a program of -o gets the
    %% build of each platform, and runs on each system (beam_com_rustler:
    %% platforms/1).
    beam_com_rustler:platforms(nif_platforms(Opts)),
    beam_com_cc:edge(nif_edge(Opts)),
    try build(Input, Output, Opts, ExtraApps, Base, Root, DepsLib)
    after
        beam_com_rustler:platforms(host),
        beam_com_cc:edge(none),
        [code:del_path(P) || P <- code:get_path(), lists:prefix(DepsLib, P)],
        file:del_dir_r(DepsLib)
    end.

%% The precompiled NIFs of a build: all, the build of each platform (a
%% program of -o), or host, the build of the computer only (the run of a
%% project, and a file for WebAssembly).
nif_platforms(#{target := ?WASM}) -> host;
nif_platforms(#{edge_only := true}) -> host;
nif_platforms(Opts) -> maps:get(nif_platforms, Opts, all).

%% The C code for WebAssembly (beam_com_cc:edge/1): wanted for a file or a
%% directory of only the edge, optional for the edge part of a program of
%% -o, and none for the run of a project (nif_platforms is host then) or
%% when the program has no edge part.
nif_edge(#{target := ?WASM}) -> wanted;
nif_edge(#{edge_only := true}) -> wanted;
nif_edge(Opts) ->
    case maps:get(edge, Opts, true) andalso maps:get(nif_platforms, Opts, all) =:= all
        andalso beam_com_wasm:edge_runtime(maps:get(root, Opts, ?ROOT)) =/= none of
        true -> optional;
        false -> none
    end.

build(Input, Output, Opts, ExtraApps0, Base0, Root, DepsLib) ->
    Wasm = maps:get(target, Opts, none) =:= ?WASM,
    %% The new file is a copy of this executable: check its format first.
    Wasm orelse check_base(Opts),
    Wasm andalso maps:is_key(allow, Opts) andalso
        throw({error, "--allow-* is for native files, not for --target wasm32", []}),
    {App0, Deps} = case filelib:is_dir(Input) of
                       true ->
                           Tool = tool(Input, Opts),
                           Ds = deps(Input, DepsLib, Tool),
                           {app_dir(Input, #{tool => Tool}), Ds};
                       false ->
                           {script(Input), []}
                   end,
    {App, ExtraApps} = case main(Input, Opts, App0) of
                           none -> {App0, ExtraApps0};
                           Main -> {with_main(App0, Main), ExtraApps0 ++ [beam_com_script]}
                       end,
    Base = maps:merge(Base0, maps:from_list([{N, D} || #{name := N} = D <- Deps])),
    Apps0 = select_apps(App, ExtraApps, Base),
    %% The priv directories that must be real files (beam_com_script).
    Extract = extract(App, [D || #{name := N} = D <- Deps, lists:member(N, Apps0)],
                      maps:get(extract_priv, Opts, [])),
    %% beam_com_script also sets the variables of --env (boot_env/3).
    Script = Extract =/= [] orelse (maps:get(build_env, Opts, []) =/= [] andalso not Wasm),
    Apps = case Script andalso not lists:member(beam_com_script, Apps0) of
               true -> select_apps(App, ExtraApps ++ [beam_com_script], Base);
               false -> Apps0
           end,
    AppX = with_extract(App, Extract),
    DepFiles = lists:append([app_files(D) || #{name := N} = D <- Deps,
                                             lists:member(N, Apps)]),
    Tmp = new_dir(filename:absname(filename:dirname(Output)),
                  "." ++ filename:basename(Output) ++ ".tmp."),
    Release = try release(AppX, Apps, Base, Tmp, Root)
              after file:del_dir_r(Tmp)
              end,
    Kept = [A || A <- Apps, is_map_key(A, Base0)],
    case Wasm of
        true ->
            %% The applications of the zip, all their files (ebin, priv).
            Zip = [{"lib/" ++ Dir ++ "/" ++ F, D}
                   || A <- Kept, Dir <- [atom_to_list(A) ++ "-" ++ maps:get(vsn, maps:get(A, Base0))],
                      {F, D} <- zip_app_files(filename:join([Root, "lib", Dir]))],
            beam_com_wasm:write(Output, #{name => atom_to_list(maps:get(name, App)),
                                          vsn => maps:get(vsn, App), kind => beam_com,
                                          files => app_files(App) ++ DepFiles ++ Release ++ Zip},
                                Opts#{root => Root});
        false ->
            Exec = programs([App | [D || #{name := N} = D <- Deps, lists:member(N, Apps)]]),
            write_exe(Output, Opts, App, Apps, Kept, DepFiles, Release, Base0, Root, Exec)
    end.

%% The names of the programs of the applications in the zip: the files of
%% priv with an execute bit (priv_files/1).
programs(Apps) ->
    [lists:flatten(["lib/", atom_to_list(N), "-", V, "/priv/", F])
     || #{name := N, vsn := V, priv_exec := Exec} <- Apps, F <- Exec].

zip_app_files(Dir) ->
    Len = length(filename:split(Dir)),
    [{filename:join(Rel), case filename:extension(F) of
                              ".beam" -> strip(Data);
                              _ -> Data
                          end}
     || Sub <- ["ebin", "priv"], F <- filelib:wildcard(filename:join([Dir, Sub, "**"])),
        filelib:is_regular(F), Rel <- [lists:nthtail(Len, filename:split(F))],
        {ok, Data} <- [read_file(F)]].

write_exe(Output, Opts, App, Apps, Kept, DepFiles, Release0, Base0, Root, Exec) ->
    {Release, Originals} = project_boot_env(Release0, maps:get(build_env, Opts, [])),
    {ok, Bin} = base(Opts),
    Files = app_files(App) ++ DepFiles ++ Release ++ without_docs(Kept, Base0, Root),
    Keep = keep(Kept, Base0, nif_libs(Files, Opts)),
    Rel = #{name => atom_to_list(maps:get(name, App)), vsn => maps:get(vsn, App), kind => beam_com},
    Edge = edge(Files, Originals, Bin, Keep, Rel, Opts, Root),
    Data = output_data(Bin, Keep, with_dirs(Files ++ sandbox_files(Opts)) ++ Edge, Edge, Exec,
                       Opts),
    write_output(Output, Data, mode(Opts)),
    summary(Output, Data, Rel, Apps, Edge, Opts).

%% A release directory: the new file has the applications of the release,
%% and the applications of the zip of beam.com that the release names but
%% does not have, in the versions of the zip (beam_com_wasm:release_files/2
%% checked them). A Mix release also gets the variables of its start
%% script (native_release/3). The files of priv with an execute bit keep
%% it in the zip (release_programs/2), and --extract-priv copies the priv
%% directories that it names at the start (boot_extract/5).
release_exe(Dir, Output, Opts, #{name := Name, vsn := Vsn, kind := Kind, files := Files0} = Rel,
            Root) ->
    check_base(Opts),
    Base0 = base_apps(Root),
    RelApps = rel_apps(Dir, Name, Vsn),
    InZip = [{A, V} || {A, V} <- RelApps,
                       not filelib:is_dir(filename:join([Dir, "lib", atom_to_list(A) ++ "-" ++ V, "ebin"]))],
    ZipDirs = ["lib/" ++ atom_to_list(A) ++ "-" ++ V ++ "/" || {A, V} <- InZip],
    Own = [F || {P, _} = F <- Files0, not lists:prefix("tmp/", P),
                not lists:any(fun(D) -> lists:prefix(D, P) end, ZipDirs)],
    Extract = release_extract(Own, maps:get(extract_priv, Opts, []) ++ platform_apps(Own), Dir),
    %% The boot script calls beam_com_script, from the zip of beam.com.
    Env = maps:get(build_env, Opts, []),
    Script = [beam_com_script || Extract =/= [] orelse Env =/= [],
                                 not lists:keymember(beam_com_script, 1, InZip)],
    Kept = [A || {A, _} <- InZip] ++ Script,
    {Native0, Changed0} = native_release(Own, Kind, Rel),
    {Native1, Changed1} = boot_extract(Native0, Changed0, Vsn, Extract, Base0),
    {Native, Changed} = release_boot_env(Native1, Changed1, Vsn, Env, Base0),
    Kind =:= mix andalso env_warning(Dir, Vsn, Opts),
    %% The runtime reads the files of the release as they are, and
    %% tmp/run.runtime.config of a Mix release (beam_com_wasm:meta/1).
    Originals = [F || {P, _} = F <- Own, lists:member(P, Changed)]
        ++ [F || {"tmp/" ++ _, _} = F <- Files0],
    {ok, Bin} = base(Opts),
    Files = Native ++ without_docs(Kept, Base0, Root),
    Keep = keep(Kept, Base0, nif_libs(Files, Opts)),
    Edge = edge(Files, Originals, Bin, Keep, maps:with([name, vsn, kind], Rel), Opts, Root),
    Data = output_data(Bin, Keep, with_dirs(Files ++ sandbox_files(Opts)) ++ Edge, Edge,
                       release_programs(Dir, Native), Opts),
    write_output(Output, Data, mode(Opts)),
    summary(Output, Data, Rel, [A || {A, _} <- RelApps], Edge, Opts).

%% The applications of the .rel file of a release directory: [{App, Vsn}].
rel_apps(Dir, Name, Vsn) ->
    File = filename:join([Dir, "releases", Vsn, Name ++ ".rel"]),
    case file:consult(File) of
        {ok, [{release, _, _, Apps}]} -> [{element(1, A), element(2, A)} || A <- Apps];
        _ -> throw({error, "~ts: not a .rel file", [File]})
    end.

%% The files of a release directory in a native file. The start script of
%% a Mix release sets RELEASE_ROOT, RELEASE_SYS_CONFIG and other
%% variables, and gives -noshell and -boot_var RELEASE_LIB ("bin/NAME
%% start"). A native file has no start script: its boot script sets the
%% variables (os:putenv/2, before the config providers), and its vm.args
%% gives the flags. The files of a rebar3 release do not change. Returns
%% the files, and the paths of the files that changed.
native_release(Files, beam_com, _Rel) ->
    {Files, []};
native_release(Files, mix, #{name := Name, vsn := Vsn}) ->
    Dir = "releases/" ++ Vsn ++ "/",
    Env = [{"RELEASE_ROOT", ?ROOT}, {"RELEASE_NAME", Name}, {"RELEASE_VSN", Vsn},
           {"RELEASE_PROG", Name}, {"RELEASE_MODE", "interactive"},
           {"RELEASE_SYS_CONFIG", ?ROOT ++ "/" ++ Dir ++ "sys"}],
    Put = [{apply, {os, putenv, [K, V]}} || {K, V} <- Env],
    Boot = Dir ++ "start.boot",
    VmArgs = Dir ++ "vm.args",
    Change = fun({P, D}) when P =:= Boot ->
                     {script, Id, Cmds} = binary_to_term(iolist_to_binary(D)),
                     {P, term_to_binary({script, Id, with_env(Cmds, Put)})};
                ({P, D}) when P =:= VmArgs ->
                     {P, [D, "\n-noshell\n-boot_var RELEASE_LIB ", ?ROOT, "/lib\n"]};
                (F) -> F
             end,
    {[Change(F) || F <- Files], [Boot, VmArgs]}.

%% The names of the files of priv with an execute bit in the release
%% directory Dir.
release_programs(Dir, Files) ->
    [P || {P, _} <- Files, priv_path(P), executable(filename:join(Dir, P))].

priv_path(P) ->
    case string:split(P, "/", all) of
        ["lib", _, "priv", _ | _] -> true;
        _ -> false
    end.

executable(File) ->
    case file:read_file_info(File) of
        {ok, #file_info{type = regular, mode = Mode}} -> Mode band 8#111 =/= 0;
        _ -> false
    end.

%% --extract-priv for a release: [{App, Vsn, Hash, Executables}] of the
%% applications that it names, and of the applications with a precompiled
%% NIF that must be a real file (platform_apps/1), as extract/3
%% gives them for the builder of a plain project. A release does not copy
%% each priv with an executable file, as that builder does: a program of
%% the zip runs as it is (docs/PROGRAMS.md), and a copy of a large priv
%% (the static files of Phoenix) costs time and disk at the first start.
release_extract(Files, Named, Dir) ->
    [release_extract_app(Files, App, Dir) || App <- lists:usort(Named)].

release_extract_app(Files, App, Dir) ->
    Prefix = "lib/" ++ atom_to_list(App) ++ "-",
    Privs = [{V, F, iolist_to_binary(D)}
             || {P, D} <- Files, lists:prefix(Prefix, P),
                {V, "/priv/" ++ F} <- [lists:splitwith(fun(C) -> C =/= $/ end,
                                                       lists:nthtail(length(Prefix), P))],
                F =/= "", lists:last(F) =/= $/],
    case Privs of
        [] ->
            throw({error, "--extract-priv ~p: the release has no application ~p with a priv "
                   "directory", [App, App]});
        [{Vsn, _, _} | _] ->
            Priv = [{F, D} || {V, F, D} <- Privs, V =:= Vsn],
            Lib = filename:join([Dir, "lib", atom_to_list(App) ++ "-" ++ Vsn, "priv"]),
            {App, Vsn, hash(Priv), [F || {F, _} <- Priv, executable(filename:join(Lib, F))]}
    end.

%% The boot script of a release with --extract-priv: beam_com_script
%% copies the priv directories after the start of stdlib, before the
%% other applications start (beam_com_script:extract/1). In embedded
%% mode, the boot loads beam_com_script with the other modules; in
%% interactive mode, the code server finds it in /zip/lib.
boot_extract(Files, Changed, _Vsn, [], _Base) ->
    {Files, Changed};
boot_extract(Files, Changed, Vsn, Extract, Base) ->
    Ebin = script_ebin(Base, "--extract-priv"),
    Boot = "releases/" ++ Vsn ++ "/start.boot",
    Stdlib = {apply, {application, start_boot, [stdlib, permanent]}},
    Cmd = fun({progress, modules_loaded} = C) ->
                  [{path, [Ebin]}, {primLoad, [beam_com_script]}, C];
             (C) when C =:= Stdlib ->
                  [C, {apply, {beam_com_script, extract, [Extract]}}];
             (C) ->
                  [C]
          end,
    Change = fun({P, D}) when P =:= Boot ->
                     {script, Id, Cmds} = binary_to_term(iolist_to_binary(D)),
                     {P, term_to_binary({script, Id, lists:flatmap(Cmd, Cmds)})};
                (F) -> F
             end,
    {[Change(F) || F <- Files], lists:usort([Boot | Changed])}.

%% The code path of beam_com_script in the zip of beam.com, for a boot
%% script of a release (Option: the option that needs it).
script_ebin(#{beam_com_script := #{vsn := V}}, _Option) ->
    "$ROOT/lib/beam_com_script-" ++ V ++ "/ebin";
script_ebin(_Base, Option) ->
    throw({error, "~ts: ~ts has no beam_com_script", [Option, beam_com:name()]}).

%% --env and --env-file in the boot script of a release:
%% beam_com_script:env/1 (boot_env/3). The runtime of the edge part reads
%% the boot as it was (Changed), and gets the variables from .release.json
%% (beam_com_wasm:meta/1).
release_boot_env(Files, Changed, _Vsn, [], _Base) ->
    {Files, Changed};
release_boot_env(Files, Changed, Vsn, Env, Base) ->
    Ebin = script_ebin(Base, "--env"),
    Boot = "releases/" ++ Vsn ++ "/start.boot",
    {[case F of
          {Boot, D} -> {Boot, boot_env(D, Env, Ebin)};
          _ -> F
      end || F <- Files],
     lists:usort([Boot | Changed])}.

%% --env and --env-file in the boot script of a project build (release/5,
%% with beam_com_script). Returns the files, and the boot as it was for
%% the edge part (the originals of edge/7).
project_boot_env(Release, []) ->
    {Release, []};
project_boot_env(Release, Env) ->
    Boots = [F || {P, _} = F <- Release, lists:suffix("/start.boot", P)],
    {[case lists:member(F, Boots) of
          true -> {P, boot_env(D, Env, none)};
          false -> F
      end || {P, D} = F <- Release],
     Boots}.

%% The boot script Data with the variables Env ([{Name, Value}]):
%% beam_com_script:env/1 sets each one that the environment of the start
%% does not have, at the place of with_env/2 (before the config providers
%% of Elixir). Ebin: the code path of beam_com_script for a boot that does
%% not load it (a release), or none.
boot_env(Data, Env, Ebin) ->
    {script, Id, Cmds0} = binary_to_term(iolist_to_binary(Data)),
    Loaded = lists:any(fun({primLoad, Mods}) -> lists:member(beam_com_script, Mods);
                          (_) -> false
                       end, Cmds0),
    Cmds = case Loaded orelse Ebin =:= none of
               true ->
                   Cmds0;
               false ->
                   lists:flatmap(fun({progress, modules_loaded} = C) ->
                                         [{path, [Ebin]}, {primLoad, [beam_com_script]}, C];
                                    (C) ->
                                         [C]
                                 end, Cmds0)
           end,
    term_to_binary({script, Id, with_env(Cmds, [{apply, {beam_com_script, env, [Env]}}])}).

%% --env NAME=VALUE and --env-file[=FILE] (beam_com:build_options/2), as
%% Deno: the variables of the program, [{Name, Value}], in the order of
%% the first place of each name. The program gets each one that its
%% environment does not have: natively, beam_com_script:env/1 in the boot;
%% at the edge, the environment of .release.json, below the variables of
%% the host (beam_com_wasm:meta/1).
%% - A file has NAME=VALUE lines (env_lines/2). In one file, the first
%%   line of a name wins.
%% - A later file wins over an earlier file.
%% - --env wins over the files, and the last --env of a name wins.
build_env(#{build_env := Env}) ->
    Env;
build_env(Opts) ->
    Files = [env_file(F) || F <- maps:get(env_files, Opts, [])],
    FromFiles = lists:foldl(fun(Vars, Acc) -> merge_env(Acc, Vars) end, [], Files),
    Given = [{check_env_name("--env", Name), Value} || {Name, Value} <- maps:get(env, Opts, [])],
    lists:foldl(fun(Var, Acc) -> merge_env(Acc, [Var]) end, FromFiles, Given).

%% Each variable of Vars in the place of the one of the same name in Acc,
%% or at the end.
merge_env(Acc, Vars) ->
    lists:foldl(fun({Name, _} = Var, A) -> lists:keystore(Name, 1, A, Var) end, Acc, Vars).

%% --env-file with no file: .env of the current directory, or of the first
%% parent directory with one (as Deno).
env_file(default) ->
    {ok, Cwd} = file:get_cwd(),
    case env_up(Cwd) of
        none -> throw({error, "--env-file: no .env in ~ts or in a parent directory", [Cwd]});
        File -> env_file(File)
    end;
env_file(File) ->
    case file:read_file(File) of
        {ok, Data} ->
            %% In one file, the first line of a name wins.
            lists:foldl(fun({Name, _} = Var, Acc) ->
                                case lists:keymember(Name, 1, Acc) of
                                    true -> Acc;
                                    false -> Acc ++ [Var]
                                end
                        end, [], env_lines(File, Data));
        {error, Reason} ->
            throw({error, "--env-file ~ts: ~ts", [File, file:format_error(Reason)]})
    end.

env_up(Dir) ->
    File = filename:join(Dir, ".env"),
    case {filelib:is_regular(File), filename:dirname(Dir)} of
        {true, _} -> File;
        {false, Dir} -> none;
        {false, Parent} -> env_up(Parent)
    end.

%% The variables of the text of an env file ([{Name, Value}], with each
%% line of a name), as the dotenv files of Deno:
%% - NAME=VALUE on each line, with "export " before it or not. A line that
%%   is empty or starts with # is a comment.
%% - A value in single quotes is as it is. A value in double quotes has
%%   the escapes \n, \r, \t, \", \\ and \$. Text after the closing quote
%%   can only be a comment.
%% - A value with no quotes ends at a # after a space or a tab, with no
%%   space at its ends.
%% Caution: Deno replaces $NAME and ${NAME} in a value with no quotes or in
%% double quotes, and beam.com does not. Such a value is an error, so the
%% same file does not give two values: put it in single quotes.
env_lines(File, Data0) ->
    Data = case Data0 of
               <<16#EF, 16#BB, 16#BF, Rest/binary>> -> Rest;
               _ -> Data0
           end,
    Text = case unicode:characters_to_list(Data) of
               L when is_list(L) -> L;
               _ -> throw({error, "--env-file ~ts: not UTF-8 text", [File]})
           end,
    Lines = string:split(Text, "\n", all),
    lists:append([env_line({File, N}, string:trim(L, both, " \t\r"))
                  || {N, L} <- lists:zip(lists:seq(1, length(Lines)), Lines)]).

env_line(_At, "") ->
    [];
env_line(_At, "#" ++ _) ->
    [];
env_line(At, "export" ++ [C | Rest]) when C =:= $\s; C =:= $\t ->
    env_line(At, string:trim(Rest, leading, " \t"));
env_line({File, N} = At, Line) ->
    case string:split(Line, "=") of
        [Name, Rest] ->
            Where = lists:flatten(io_lib:format("~ts:~b", [File, N])),
            [{check_env_name(Where, string:trim(Name, trailing, " \t")), env_value(At, Rest)}];
        _ ->
            throw({error, "~ts:~b: not NAME=VALUE", [File, N]})
    end.

env_value(At, Raw) ->
    case string:trim(Raw, leading, " \t") of
        [$' | Rest] ->
            case string:split(Rest, "'") of
                [Value, After] -> after_quote(At, After), Value;
                _ -> env_error(At, "no closing quote")
            end;
        [$" | Rest] ->
            double_quoted(At, Rest, []);
        _ ->
            no_expand(At, string:trim(unquoted(Raw, []), both, " \t"))
    end.

unquoted([C, $# | _], Acc) when C =:= $\s; C =:= $\t -> lists:reverse(Acc);
unquoted([C | Rest], Acc) -> unquoted(Rest, [C | Acc]);
unquoted([], Acc) -> lists:reverse(Acc).

double_quoted(At, [$\\, C | Rest], Acc) ->
    E = case C of
            $n -> "\n";
            $r -> "\r";
            $t -> "\t";
            _ when C =:= $"; C =:= $\\; C =:= $$ -> [C];
            _ -> [$\\, C]
        end,
    double_quoted(At, Rest, lists:reverse(E, Acc));
double_quoted(At, [$" | After], Acc) ->
    after_quote(At, After),
    lists:reverse(Acc);
double_quoted(At, [$$, C | _], _Acc) when C =:= ${; C =:= $_; C >= $A, C =< $Z;
                                          C >= $a, C =< $z ->
    no_expand(At, [$$, C]);
double_quoted(At, [C | Rest], Acc) ->
    double_quoted(At, Rest, [C | Acc]);
double_quoted(At, [], _Acc) ->
    env_error(At, "no closing quote").

after_quote(At, After) ->
    case string:trim(After, leading, " \t") of
        "" -> ok;
        "#" ++ _ -> ok;
        _ -> env_error(At, "text after the closing quote")
    end.

no_expand(At, Value) ->
    case re:run(Value, "\\$[A-Za-z_{]", [unicode]) of
        nomatch -> Value;
        _ -> env_error(At, "beam.com does not replace $NAME: put this value in single quotes")
    end.

env_error({File, N}, Text) ->
    throw({error, "~ts:~b: ~ts", [File, N, Text]}).

%% A name of letters, digits and _, not a variable of the runtime: the
%% boot sets these, and the host reads them before the boot.
check_env_name(Where, Name) ->
    Upper = string:uppercase(Name),
    re:run(Name, "^[A-Za-z_][A-Za-z0-9_]*$", [unicode]) =:= nomatch andalso
        throw({error, "~ts: ~ts is not a name of letters, digits and _", [Where, Name]}),
    Runtime = lists:any(fun(P) -> lists:prefix(P, Upper) end, ["RELEASE_", "ERL_", "BEAM_", "WASM_HOST"])
        orelse lists:member(Upper, ["ROOTDIR", "BINDIR", "EMU", "PROGNAME"]),
    Runtime andalso
        throw({error, "~ts: ~ts is a variable of the runtime: set it where the program runs",
               [Where, Name]}),
    Name.

%% The start script of a Mix release runs releases/VSN/env.sh, and a
%% native file has no start script: a warning when env.sh has a line that
%% is not a comment.
env_warning(Dir, Vsn, Opts) ->
    File = filename:join([Dir, "releases", Vsn, "env.sh"]),
    Commands = case file:read_file(File) of
                   {ok, Data} ->
                       [L || L0 <- string:split(unicode:characters_to_list(Data), "\n", all),
                             L <- [string:trim(L0)], L =/= "", hd(L) =/= $#];
                   {error, _} ->
                       []
               end,
    Commands =:= [] orelse maps:get(quiet, Opts, false) orelse
        io:format(standard_error,
                  "~ts: warning: ~ts has commands, and the file does not run them: "
                  "set its variables when you start the file~n",
                  [beam_com:name(), File]).

%% The commands of the variables, before the config providers of Elixir,
%% else after the start of stdlib.
with_env(Cmds, Put) ->
    Provider = {apply, {'Elixir.Config.Provider', boot, []}},
    After = case lists:member(Provider, Cmds) of
                true -> fun(C) -> C =:= Provider end;
                false -> fun(C) -> element(1, C) =:= apply andalso
                                       element(2, C) =:= {application, start_boot, [stdlib, permanent]} end
            end,
    lists:flatmap(fun(C) ->
                          case {After(C), C =:= Provider} of
                              {true, true} -> Put ++ [C];
                              {true, false} -> [C | Put];
                              {false, _} -> [C]
                          end
                  end, Cmds).

%% The edge part of the new file (beam_com_wasm:overlay/4), at the end of
%% its zip: a reader gets it with the central directory. The runtime sees
%% the files of the zip, with Originals in their place. A file that the
%% zip of beam.com gives has no data here (the runtime reads it as it
%% is), but the NIF module of exqlite, which the edge part replaces.
edge(Files, Originals, Bin, Keep, Rel, Opts, Root) ->
    case maps:get(edge, Opts, true) of
        false ->
            [];
        true ->
            Names = sets:from_list([P || {P, _} <- Files], [{version, 2}]),
            InZip = [{N, kept_data(N, Root)} || N <- beam_com_zip:entries(Bin), Keep(N),
                                                lists:prefix("lib/", N), lists:last(N) =/= $/,
                                                not sets:is_element(N, Names)],
            Native = Files ++ InZip,
            Release = fun(P) -> lists:prefix("lib/", P) orelse lists:prefix("releases/", P) end,
            View = [{P, proplists:get_value(P, Originals, D)} || {P, D} <- Native, Release(P)]
                ++ [F || {P, _} = F <- Originals, not lists:keymember(P, 1, Native)],
            beam_com_wasm:overlay(View, Native, Rel, Opts#{root => Root})
    end.

kept_data(Name, Root) ->
    case lists:suffix("/ebin/Elixir.Exqlite.Sqlite3NIF.beam", Name) of
        true ->
            {ok, Data} = read_file(filename:join(Root, Name)),
            Data;
        false ->
            <<>>
    end.

%% --target wasm32 with -o FILE.com: the entries that the WebAssembly
%% runtime reads (lib/, releases/ and .wasm/, see app.com.js of wasm_host)
%% and the licenses, in a zip with no native program before them. The NIF
%% libraries for a CPU are not in it (beam_com_wasm:native_file/1).
output_data(Bin, Keep, New, Edge, _Exec, #{edge_only := true}) ->
    Edge =:= [] andalso
        throw({error, "--target wasm32: there is no WebAssembly runtime in ~ts, so no edge part",
               [beam_com:name()]}),
    Exe = iolist_to_binary(beam_com_zip:write(Bin, Keep, New)),
    beam_com_zip:only(Exe, fun edge_entry/1);
output_data(Bin, Keep, New, _Edge, Exec, Opts) ->
    exe_data(Bin, Keep, New, Exec, Opts).

edge_entry(Name) ->
    lists:any(fun(Dir) -> lists:prefix(Dir, Name) end, ["lib/", "releases/", ".wasm/", "licenses/"])
        andalso not beam_com_wasm:native_file(Name).

%% A file of only the edge part is not a program.
mode(#{edge_only := true}) -> 8#644;
mode(_Opts) -> 8#755.

exe_data(Bin, Keep, New, Exec, Opts) ->
    case Opts of
        #{target := Target} ->
            native(Target, iolist_to_binary(beam_com_zip:write(Bin, Keep, New, Exec)));
        _ ->
            beam_com_zip:write(Bin, Keep, New, Exec)
    end.

summary(Output, Data, #{name := Name, vsn := Vsn}, Apps, Edge, Opts) ->
    maps:get(quiet, Opts, false) orelse
        io:format("~ts: wrote ~ts (~b bytes)~n"
                  "  release: ~ts ~ts~n"
                  "  applications: ~ts~n"
                  "  ~ts~n",
                  [beam_com:name(), Output, iolist_size(Data), Name, Vsn,
                   lists:join(" ", [atom_to_list(A) || A <- Apps]),
                   case {Edge, maps:get(edge, Opts, true)} of
                       _ when is_map_key(edge_only, Opts) ->
                           io_lib:format("edge only: ~b files (~b bytes) for the WebAssembly runtime, "
                                         "no native program",
                                         [length(Edge), iolist_size([D || {_, D} <- Edge])]);
                       {[], false} -> "edge: none (--no-edge)";
                       {[], true} -> ["edge: none (no WebAssembly runtime in ", beam_com:name(), ")"];
                       _ -> io_lib:format("edge: ~b files (~b bytes) for the WebAssembly runtime",
                                          [length(Edge), iolist_size([D || {_, D} <- Edge])])
                   end]).

%% ERTS in BEAM.com is the Unix build also on Windows (os:type() is
%% {unix, windows}), so the filename module does not take "\\" as a
%% separator, but Windows does: "bin\\x.com" would be one file name in the
%% directory ".". Paths from the command line get "/" instead. A drive
%% ("C:\\x") becomes the form of Cosmopolitan ("/C/x"): for the filename
%% module, "C:/x" is a relative path, and filename:absname/1 would put
%% the working directory in front of it.
slashes(Path, {_, windows}) ->
    case lists:flatten(string:replace(Path, "\\", "/", all)) of
        [L, $:, $/ | Rest] when L >= $A, L =< $Z; L >= $a, L =< $z -> [$/, L, $/ | Rest];
        [L, $:] when L >= $A, L =< $Z; L >= $a, L =< $z -> [$/, L];
        P -> P
    end;
slashes(Path, _) -> Path.

%% The sandbox of the program (see beam_com.c): /zip/.allow has one
%% permission on each line, as the --allow-* flags without "--allow-":
%% "read", "read=/etc,/srv", "write=/tmp", "net", "net=example.com:443",
%% "run=git", or "all".
sandbox_files(#{allow := Allow}) ->
    [{".allow", allow_lines(Allow)}];
sandbox_files(_) ->
    [].

allow_lines(#{all := true}) ->
    "all\n";
allow_lines(Allow) ->
    [[allow_line(K, V), "\n"] || K <- [read, write, net, run],
                                 V <- [maps:get(K, Allow, none)], V =/= none].

allow_line(K, all) -> atom_to_list(K);
allow_line(net, true) -> "net";
allow_line(K, List) -> [atom_to_list(K), "=", lists:join(",", List)].

%% One --allow-* flag (or -R, -W, -N, -A), as the permission flags of
%% Deno, added to the permissions so far. A flag without a list allows
%% all; lists add up.
allow(Flag, Allow) ->
    case allow_flag(Flag) of
        {all, _} -> Allow#{all => true};
        {net, none} -> Allow#{net => true};
        {net, Value} ->
            case {maps:get(net, Allow, []), string:lexemes(Value, ",")} of
                {_, []} -> throw({error, "~ts needs a list after \"=\"", [Flag]});
                {true, _} -> Allow;
                {Old, New} ->
                    Hosts = Old ++ [H || H <- lists:usort([net_host(N) || N <- New]),
                                         not lists:member(H, Old)],
                    length(Hosts) =< 64 orelse
                        throw({error, "--allow-net takes 64 hosts or fewer", []}),
                    case [H || "*." ++ _ = H <- Hosts, not lists:member(H, Old)] of
                        [] ->
                            ok;
                        Wild ->
                            Rules = public_suffixes(),
                            lists:foreach(fun(H) -> net_warning(H, Rules) end, Wild)
                    end,
                    Allow#{net => Hosts}
            end;
        {K, none} when K =:= read; K =:= write; K =:= run -> Allow#{K => all};
        {K, Value} when K =:= read; K =:= write; K =:= run ->
            case {maps:get(K, Allow, []), string:lexemes(Value, ",")} of
                {_, []} -> throw({error, "~ts needs a list after \"=\"", [Flag]});
                {all, _} -> Allow;
                {Old, New} -> Allow#{K => Old ++ [N || N <- New, not lists:member(N, Old)]}
            end;
        unsupported ->
            throw({error, "~ts is not supported: the sandbox cannot enforce it "
                   "(see beam.com --help)", [Flag]});
        unknown ->
            throw({error, "unknown option ~ts", [Flag]})
    end.

%% One host of --allow-net=HOST,..., with the rules of beam_com_net_rule()
%% in c_src/cosmo/beam_com_net.c: a name, *.DOMAIN (each name under
%% DOMAIN, which has two labels or more), an IPv4 address, or an IPv6
%% address (in brackets with a port), each with an optional :PORT. Names
%% are in lower case, with no dot at the end.
net_host(Text) ->
    Host = string:lowercase(string:trim(Text)),
    Bad = fun(What) -> throw({error, "--allow-net: ~ts: ~ts", [What, Text]}) end,
    {Addr, Port} =
        case Host of
            "[" ++ Rest ->
                case string:split(Rest, "]") of
                    [A, ""] -> {{ipv6, A}, none};
                    [A, ":" ++ P] -> {{ipv6, A}, P};
                    _ -> Bad("a bad IPv6 address")
                end;
            _ ->
                case string:split(Host, ":", all) of
                    [H] -> {H, none};
                    [H, P] -> {H, P};
                    _ -> {{ipv6, Host}, none}
                end
        end,
    Port =:= none orelse net_port(Port) orelse Bad("a bad port"),
    case Addr of
        {ipv6, A6} ->
            case inet:parse_ipv6strict_address(A6) of
                {ok, _} -> ok;
                _ -> Bad("a bad IPv6 address")
            end;
        "*." ++ Domain ->
            Name = string:trim(Domain, trailing, "."),
            net_name(Name) andalso length(string:split(Name, ".", all)) >= 2 orelse
                Bad("a bad domain (*.DOMAIN needs two labels or more)");
        Name0 ->
            Name = string:trim(Name0, trailing, "."),
            case inet:parse_ipv4strict_address(Name) of
                {ok, _} -> ok;
                _ ->
                    lists:all(fun(C) -> C =:= $. orelse (C >= $0 andalso C =< $9) end, Name)
                        andalso Bad("a bad IPv4 address"),
                    net_name(Name) orelse Bad("a bad host")
            end
    end,
    case {Addr, Port} of
        {{ipv6, _}, _} -> Host;
        {_, none} -> string:trim(Addr, trailing, ".");
        {_, _} -> string:trim(Addr, trailing, ".") ++ ":" ++ Port
    end.

%% A warning for *.DOMAIN when other owners can have names under DOMAIN
%% (net_shared/2): the program can then send data to a host of another
%% owner, for example a bucket of S3 or a site of github.io.
net_warning("*." ++ Host, Rules) ->
    Domain = hd(string:split(Host, ":")),
    case net_shared(Domain, Rules) of
        false ->
            ok;
        Suffix ->
            io:format(standard_error,
                      "~ts: warning: --allow-net=*.~ts: ~ts is in the Public Suffix List, "
                      "so other owners can have names under ~ts~n",
                      [beam_com:name(), Host, Suffix, Domain])
    end.

%% The public suffix that is DOMAIN or is under DOMAIN, or false. Rules:
%% the names of the Public Suffix List, "*.NAME" for each name under NAME
%% (one label), and "!NAME" for a name that is not a suffix. A rule
%% "*.DOMAIN" makes each name under DOMAIN a suffix.
net_shared(Domain, Rules) ->
    Under = "." ++ Domain,
    Exact = lists:member(Domain, Rules) orelse
        (lists:any(fun("*." ++ Parent) -> lists:suffix("." ++ Parent, Domain) andalso
                                              length(string:split(Domain, ".", all)) =:=
                                                  length(string:split(Parent, ".", all)) + 1;
                      (_) -> false
                   end, Rules)
         andalso not lists:member("!" ++ Domain, Rules)),
    case Exact of
        true ->
            Domain;
        false ->
            case [Name || R <- Rules, hd(R) =/= $!,
                          Name <- [case R of "*." ++ N -> N; _ -> R end],
                          lists:suffix(Under, Name) orelse R =:= "*." ++ Domain] of
                [] -> false;
                [Name | _] -> Name
            end
    end.

%% The rules of lib/beam_com/priv/public_suffix_list.dat (ASCII only:
%% the names of the list are in lower case). None when the file is not
%% there.
public_suffixes() ->
    case code:priv_dir(beam_com) of
        {error, _} ->
            [];
        Dir ->
            case file:read_file(filename:join(Dir, "public_suffix_list.dat")) of
                {ok, Data} ->
                    [binary_to_list(R) || Line <- binary:split(Data, <<"\n">>, [global]),
                                          [R | _] <- [string:lexemes(Line, " \t\r")],
                                          binary:first(R) =/= $/,
                                          lists:all(fun(C) -> C < 128 end, binary_to_list(R))];
                {error, _} ->
                    []
            end
    end.

net_port(Port) ->
    case string:to_integer(Port) of
        {N, []} -> N >= 1 andalso N =< 65535 andalso length(Port) =< 5;
        _ -> false
    end.

net_name(Name) ->
    Labels = string:split(Name, ".", all),
    length(Name) =< 253 andalso Name =/= "" andalso
        lists:all(fun(L) ->
                          L =/= "" andalso length(L) =< 63 andalso
                              lists:all(fun(C) -> (C >= $a andalso C =< $z) orelse
                                                      (C >= $0 andalso C =< $9) orelse
                                                      C =:= $- orelse C =:= $_
                                        end, L)
                  end, Labels).

allow_flag("-R") -> {read, none};
allow_flag("-W") -> {write, none};
allow_flag("-N") -> {net, none};
allow_flag("-A") -> {all, none};
allow_flag("--deny-" ++ _) -> unsupported;
allow_flag("--allow-" ++ Rest) ->
    {Name, Value} = case string:split(Rest, "=") of
                        [N] -> {N, none};
                        [N, V] -> {N, V}
                    end,
    case Name of
        "read" -> {read, Value};
        "write" -> {write, Value};
        "net" -> {net, Value};
        "run" -> {run, Value};
        "all" when Value =:= none -> {all, none};
        _ when Name =:= "env"; Name =:= "sys"; Name =:= "ffi";
               Name =:= "import"; Name =:= "hrtime" -> unsupported;
        _ -> unknown
    end;
allow_flag(_) ->
    unknown.

%% --target TARGET: a file for one system, as Cosmopolitan's assimilate
%% makes it. The APE file starts with a shell script, which has the
%% headers of the native formats: printf '...' writes the 64-byte ELF
%% header of each CPU, and a dd command copies the Mach-O header of
%% x86_64 from inside the file. The new file starts with that header; the
%% rest does not change, so the offsets of the zip stay correct. Apple
%% Silicon runs APE files only through the APE loader (no arm64 Mach-O).
%%
%% The names are the target triples of Rust (as deno compile uses them),
%% and the shorter ones of Zig: {Triple, Aliases, Header}.
-define(TARGETS,
        [{"x86_64-unknown-linux-gnu", ["x86_64-linux"], {elf, 16#3e, sysv}},
         {"aarch64-unknown-linux-gnu", ["aarch64-linux"], {elf, 16#b7, sysv}},
         {"x86_64-unknown-freebsd", ["x86_64-freebsd"], {elf, 16#3e, freebsd}},
         {"x86_64-apple-darwin", ["x86_64-macos"], {macho, 16#01000007}},
         %% Not a native file: a directory with the Workers of Cloudflare
         %% (beam_com_wasm).
         {"wasm32-unknown-emscripten", ["wasm32"], wasm}]).

%% The triple of a target name (or of an alias).
check_target(Name) ->
    case [T || {T, Aliases, _} <- ?TARGETS, Name =:= T orelse lists:member(Name, Aliases)] of
        [Triple] -> Triple;
        [] when Name =:= "aarch64-apple-darwin"; Name =:= "aarch64-macos" ->
            throw({error, "~ts: Apple Silicon has no native form; the APE file "
                   "runs there with the APE loader (build without --target)", [Name]});
        [] ->
            throw({error, "unknown target ~ts (one of: ~ts)",
                   [Name, lists:join(", ", [[T, " (", lists:join(", ", A), ")"]
                                            || {T, A, _} <- ?TARGETS])]})
    end.

native(Target, Bin) ->
    {_, _, Header} = lists:keyfind(Target, 1, ?TARGETS),
    case {base_kind(Bin), Header} of
        {{elf, Machine, _}, {elf, Machine, Abi}} ->
            %% A native file of this CPU (see check_base/2): only the OS
            %% ABI can be different.
            <<Ident:7/binary, OsAbi, Rest/binary>> = Bin,
            load_at_zero(<<Ident/binary, (native_abi(Abi, OsAbi)), Rest/binary>>);
        {{macho, Cpu}, {macho, Cpu}} ->
            Bin;
        _ ->
            Head = case Header of
                       {elf, Machine, Abi} -> elf_header(Bin, Machine, Abi);
                       {macho, Cpu} -> macho_header(Bin, Cpu)
                   end,
            load_at_zero(<<Head/binary,
                           (binary:part(Bin, byte_size(Head), byte_size(Bin) - byte_size(Head)))/binary>>)
    end.

%% Rosetta of Apple (x86_64 Linux on Apple Silicon) refuses an ELF file
%% whose first PT_LOAD segment does not start at the file offset 0. In the
%% APE file, the code of x86_64 starts after the shell script, at 0x10000.
%% The new segment starts at the offset 0 and at an address that is lower
%% by the same amount, so the head of the file maps below the code. The
%% other segments, the entry point and p_paddr do not change. An aarch64
%% file does not change: Rosetta does not run it, and its code starts far
%% into the file. A file with no such segment does not change either.
load_at_zero(<<127, "ELF", 2, 1, _:10/binary, _Type:16/little, 16#3e:16/little, _:12/binary,
               PhOff:64/little, _:14/binary, PhEntSize:16/little, PhNum:16/little,
               _/binary>> = Bin) when PhEntSize >= 56 ->
    first_load(Bin, PhOff, PhEntSize, PhNum);
load_at_zero(Bin) ->
    Bin.

first_load(Bin, _, _, 0) ->
    Bin;
first_load(Bin, Off, Size, N) when Off + 56 =< byte_size(Bin) ->
    case Bin of
        <<Before:Off/binary, 1:32/little, Flags:32/little, Offset:64/little, Vaddr:64/little,
          Paddr:64/little, FileSz:64/little, MemSz:64/little, Align:64/little,
          After/binary>> when Offset > 0, Vaddr >= Offset ->
            <<Before/binary, 1:32/little, Flags:32/little, 0:64, (Vaddr - Offset):64/little,
              Paddr:64/little, (FileSz + Offset):64/little, (MemSz + Offset):64/little,
              Align:64/little, After/binary>>;
        <<_:Off/binary, 1:32/little, _/binary>> ->
            Bin;
        _ ->
            first_load(Bin, Off + Size, Size, N - 1)
    end;
first_load(Bin, _, _, _) ->
    Bin.

%% The kernels other than FreeBSD do not look at the OS ABI; assimilate
%% sets it to System V (0) for them. FreeBSD needs its own (9).
native_abi(sysv, 9) -> 0;
native_abi(sysv, OsAbi) -> OsAbi;
native_abi(freebsd, _) -> 9.

%% The format of the file that the new file is a copy of (this
%% executable): an APE file, or a native file (made with --target, or
%% with --assimilate of the APE loader), or unknown.
base_kind(<<"MZqFpD", _/binary>>) -> ape;
base_kind(<<"jartsr", _/binary>>) -> ape;
base_kind(<<127, "ELF", 2, _, _, OsAbi, _:8/binary, _Type:16/little, Machine:16/little,
            _/binary>>) -> {elf, Machine, OsAbi};
base_kind(<<16#feedfacf:32/little, Cpu:32/little, _/binary>>) -> {macho, Cpu};
base_kind(_) -> unknown.

%% The first bytes of this executable, when it can be read (else the
%% error comes later, from read_file/1).
check_base(Opts) ->
    Exe = case Opts of
              #{exe := E} -> E;
              _ ->
                  case {base_env(), init:get_argument(beam_com_exe)} of
                      {false, {ok, [[E]]}} -> E;
                      {false, _} -> none;
                      {E, _} -> E
                  end
          end,
    case Exe =/= none andalso file:open(Exe, [read, binary, raw]) of
        {ok, File} ->
            Head = file:read(File, 64),
            ok = file:close(File),
            case Head of
                {ok, Bin} -> check_base(Bin, maps:get(target, Opts, none));
                _ -> ok
            end;
        _ ->
            ok
    end.

%% A native base gives a native file, which runs only on one system.
%% Without --target, the user did not ask for that: stop, with what to do.
%% With --target, the base must be a file for the CPU of the target. An
%% APE base, or one of unknown format, is not checked.
check_base(Bin, Target) ->
    case {base_kind(Bin), Target} of
        {ape, _} -> ok;
        {unknown, _} -> ok;
        {Kind, none} ->
            throw({error, "this is a native file (~ts), not an APE file: a program built "
                   "from it runs only on this system. Build with the APE file of beam.com, "
                   "or give --target to make a native file", [kind_name(Kind)]});
        {Kind, _} ->
            {_, _, Header} = lists:keyfind(Target, 1, ?TARGETS),
            case {Kind, Header} of
                {{elf, Machine, _}, {elf, Machine, _}} -> ok;
                {{macho, Cpu}, {macho, Cpu}} -> ok;
                _ ->
                    throw({error, "this is a native file (~ts), not an APE file: it cannot "
                           "make a file for ~ts. Build with the APE file of beam.com",
                           [kind_name(Kind), Target]})
            end
    end.

kind_name({elf, Machine, _}) -> ["ELF, ", cpu_name(Machine)];
kind_name({macho, Cpu}) -> ["Mach-O, ", cpu_name(Cpu)].

cpu_name(16#3e) -> "x86_64";
cpu_name(16#b7) -> "aarch64";
cpu_name(16#01000007) -> "x86_64";
cpu_name(16#0100000c) -> "arm64";
cpu_name(N) -> io_lib:format("CPU ~.16#", [N]).

%% The ELF header in a printf '...' of the first 8 KB, for the CPU.
elf_header(Bin, Machine, Abi) ->
    Script = binary:part(Bin, 0, min(8192, byte_size(Bin))),
    Headers = [H || {Pos, Len} <- binary:matches(Script, <<"printf '">>),
                    H <- [printf_bytes(binary:part(Script, Pos + Len,
                                                   byte_size(Script) - Pos - Len), <<>>)],
                    byte_size(H) =:= 64,
                    match_elf(H, Machine)],
    case Headers of
        [<<Ident:7/binary, OsAbi, Rest/binary>> | _] ->
            %% The kernels other than FreeBSD do not look at the OS ABI;
            %% assimilate sets it to System V (0) for them.
            NewAbi = case {Abi, OsAbi} of
                         {sysv, 9} -> 0;
                         _ -> OsAbi
                     end,
            <<Ident/binary, NewAbi, Rest/binary>>;
        [] ->
            throw({error, "no ELF header for this CPU in the APE file", []})
    end.

match_elf(<<127, "ELF", 2, _:11/binary, _Type:16/little, M:16/little, _/binary>>, M) -> true;
match_elf(_, _) -> false.

%% The bytes of a printf format: \NNN is an octal byte, ' ends it.
printf_bytes(<<$', _/binary>>, Acc) -> Acc;
printf_bytes(<<$\\, A, B, C, Rest/binary>>, Acc)
  when A >= $0, A =< $7, B >= $0, B =< $7, C >= $0, C =< $7 ->
    printf_bytes(Rest, <<Acc/binary, ((A - $0) * 64 + (B - $0) * 8 + C - $0)>>);
printf_bytes(<<$\\, A, B, Rest/binary>>, Acc)
  when A >= $0, A =< $7, B >= $0, B =< $7 ->
    printf_bytes(Rest, <<Acc/binary, ((A - $0) * 8 + B - $0)>>);
printf_bytes(<<$\\, A, Rest/binary>>, Acc) when A >= $0, A =< $7 ->
    printf_bytes(Rest, <<Acc/binary, (A - $0)>>);
printf_bytes(<<C, Rest/binary>>, Acc) ->
    printf_bytes(Rest, <<Acc/binary, C>>);
printf_bytes(<<>>, _) ->
    <<>>.

%% The Mach-O header that a dd command of the script copies: bs, skip
%% and count give its place and size in the file.
macho_header(Bin, Cpu) ->
    Script = binary:part(Bin, 0, min(8192, byte_size(Bin))),
    Re = "bs=(['\"] *)?(\\$\\(\\( *)?([0-9]+)( *\\)\\))?( *['\"])? +"
         "skip=(['\"] *)?(\\$\\(\\( *)?([0-9]+)( *\\)\\))?( *['\"])? +"
         "count=(['\"] *)?(\\$\\(\\( *)?([0-9]+)",
    Matches = case re:run(Script, Re, [global, {capture, [3, 8, 13], list}]) of
                  {match, M} -> M;
                  nomatch -> []
              end,
    Headers = [binary:part(Bin, Offset, Size)
               || [Bs, Skip, Count] <- Matches,
                  Offset <- [list_to_integer(Skip) * list_to_integer(Bs)],
                  Size <- [list_to_integer(Count) * list_to_integer(Bs)],
                  Offset >= 64, Size >= 32, Offset + Size =< byte_size(Bin),
                  binary:part(Bin, Offset, 8) =:= <<16#feedfacf:32/little, Cpu:32/little>>],
    case Headers of
        [H | _] -> H;
        [] -> throw({error, "no Mach-O header for this CPU in the APE file", []})
    end.

%% The layout of an application directory: rebar3 (src/*.app.src) or
%% Mix (mix.exs). A directory with both is a rebar3 one, unless
%% --tool mix.
tool(Dir, Opts) ->
    case Opts of
        #{tool := Tool} -> Tool;
        _ ->
            Rebar = filelib:is_regular(filename:join(Dir, "rebar.config"))
                orelse filelib:wildcard(filename:join([Dir, "src", "*.app.src"])) =/= [],
            case {Rebar, beam_com_elixir:is_mix(Dir)} of
                {false, true} -> mix;
                _ -> rebar
            end
    end.

%% The module whose main/1 runs after the start of an application
%% program: --main, or the escript of rebar.config ("-escript main M" in
%% escript_emu_args, or escript_main_app) or of mix.exs
%% (escript: [main_module: M]). One-file programs have their own.
main(Input, Opts, #{script := true}) ->
    maps:get(main, Opts, none) =:= none orelse
        throw({error, "~ts: --main is for application directories", [Input]}),
    none;
main(Input, Opts, #{beams := Beams}) ->
    Main = case Opts of
               #{main := M} -> M;
               _ -> escript_main(Input, tool(Input, Opts))
           end,
    case Main =:= none orelse lists:keyfind(Main, 1, Beams) of
        true -> none;
        false -> throw({error, "the main module ~p is not in ~ts", [Main, Input]});
        {Main, Beam} ->
            lists:member({main, 1}, exports(Beam)) orelse
                throw({error, "~p does not export main/1", [Main]}),
            Main
    end.

escript_main(Dir, rebar) ->
    Terms = case file:consult(filename:join(Dir, "rebar.config")) of
                {ok, T} -> T;
                _ -> []
            end,
    Emu = proplists:get_value(escript_emu_args, Terms, ""),
    case re:run(Emu, "-escript\\s+main\\s+([A-Za-z0-9_@.]+)", [{capture, all_but_first, list}]) of
        {match, [M]} -> list_to_atom(M);
        nomatch -> proplists:get_value(escript_main_app, Terms, none)
    end;
escript_main(Dir, mix) ->
    #{escript := Escript} = beam_com_elixir:mix_project(Dir),
    proplists:get_value(main_module, Escript, none).

%% The program runs Main:main/1 after the start: vm.args gets
%% "-s beam_com_script main Main" (see beam_com_script:main/1).
with_main(#{config := Config} = App, Main) ->
    VmArgs = proplists:get_value("vm.args", Config, <<"-noshell\n">>),
    Line = ["-s beam_com_script main ", atom_to_list(Main), "\n"],
    New = iolist_to_binary([string:trim(VmArgs, trailing), "\n", Line]),
    App#{config := lists:keystore("vm.args", 1, Config, {"vm.args", New})}.

%% The files of a priv directory, and the ones that are executable.
priv_files(PrivDir) ->
    Files = [F || F <- filelib:wildcard("**", PrivDir),
                  filelib:is_regular(filename:join(PrivDir, F))],
    Priv = [{F, element(2, {ok, _} = file:read_file(filename:join(PrivDir, F)))} || F <- Files],
    Exec = [F || F <- Files,
                 {ok, #file_info{mode = Mode}} <- [file:read_file_info(filename:join(PrivDir, F))],
                 Mode band 8#111 =/= 0],
    {Priv, Exec}.

%% The priv directories that the program copies to real files at start
%% (beam_com_script:extract/2): the ones with an executable file, and
%% the ones of --extract-priv. [{App, Vsn, Hash, Executables}]; the hash
%% of the files names the directory in the cache.
extract(App, Deps, Named) ->
    All = [App | Deps],
    HasPriv = fun(Name) ->
                      lists:any(fun(#{name := N, priv := P}) -> N =:= Name andalso P =/= [] end, All)
              end,
    [throw({error, "--extract-priv ~p: the program has no application ~p with a "
            "priv directory", [Name, Name]}) || Name <- Named, not HasPriv(Name)],
    [{N, V, hash(Priv), Exec}
     || #{name := N, vsn := V, priv := Priv, priv_exec := Exec} <- All,
        Priv =/= [], Exec =/= [] orelse lists:member(N, Named)
            orelse lists:any(fun({F, _}) -> platform_file(F) end, Priv)].

%% A file of the build of a platform of a precompiled NIF, in a folder
%% beam_com-PLATFORM (beam_com_rustler:platforms/1). The program copies
%% such a priv directory at its start: dyld on Apple silicon loads only a
%% real file, and the copy has only the build of the computer
%% (beam_com_script:extract/2).
platform_file(File) ->
    lists:any(fun(D) -> lists:prefix("beam_com-", D) end,
              tl(lists:reverse(filename:split(File)))).

%% The applications of the files of a release whose priv directories must
%% be real files for the load of a NIF: the builds of a platform of a
%% precompiled NIF (platform_file/1), or a dylib of macOS (dylib/2). The
%% run of a project has only the build of the computer, with no folder of
%% a platform.
platform_apps(Files) ->
    lists:usort([list_to_atom(App)
                 || {"lib/" ++ P, D} <- Files,
                    [AppVsn, "priv/" ++ F] <- [string:split(P, "/")],
                    platform_file(F) orelse dylib(F, D),
                    [App, _Vsn] <- [string:split(AppVsn, "-", trailing)]]).

%% A NIF library of macOS: a Mach-O file of 64 bits of the type MH_DYLIB
%% (6) or MH_BUNDLE (8). dyld loads only a real file.
dylib(File, Data) ->
    lists:member(filename:extension(File), [".so", ".dylib"]) andalso
        case iolist_to_binary(Data) of
            <<16#FEEDFACF:32/little, _Cpu:64, Type:32/little, _/binary>> ->
                Type =:= 6 orelse Type =:= 8;
            _ ->
                false
        end.

hash(Priv) ->
    Data = [[F, 0, integer_to_list(byte_size(D)), 0, D] || {F, D} <- lists:sort(Priv)],
    string:lowercase(binary_to_list(binary:part(binary:encode_hex(crypto:hash(sha256, Data)), 0, 16))).

%% sys.config with the list for beam_com_script.
with_extract(App, []) ->
    App;
with_extract(#{config := Config} = App, Extract) ->
    Terms = case proplists:get_value("sys.config", Config) of
                undefined -> [];
                Data ->
                    {ok, Tokens, _} = erl_scan:string(unicode:characters_to_list(Data)),
                    {ok, T} = erl_parse:parse_term(Tokens),
                    T
            end,
    New = Terms ++ [{beam_com_script, [{extract, Extract}]}],
    App#{config := lists:keystore("sys.config", 1, Config,
                                  {"sys.config", io_lib:format("~tp.~n", [New])})}.

default_output(Input) ->
    filename:rootname(filename:basename(Input), filename:extension(Input)) ++ ".com".

%% The executable that runs, from beam_com.c.
%% The file that a native build copies, and its bytes: BEAM_COM_BASE, else
%% this executable. A beam.com that --assimilate made a native file can so
%% still make APE files (pages-app.yml): BEAM_COM_BASE names the APE file of
%% the same version, whose zip has the same applications.
%% exe (for the tests): the path of this executable.
base(Opts) ->
    Exe = case Opts of
              #{exe := E} -> E;
              _ -> executable()
          end,
    case base_env() of
        false ->
            read_file(Exe);
        File ->
            {ok, Bin} = read_file(File),
            {ok, Self} = read_file(Exe),
            beam_com_zip:entries(Bin) =:= beam_com_zip:entries(Self) orelse
                throw({error, "BEAM_COM_BASE: ~ts is not a copy of this beam.com (its zip has other files)", [File]}),
            {ok, Bin}
    end.

base_env() ->
    case os:getenv("BEAM_COM_BASE") of
        false -> false;
        "" -> false;
        File -> File
    end.

executable() ->
    case init:get_argument(beam_com_exe) of
        {ok, [[Exe]]} -> Exe;
        _ -> throw({error, "the path of beam.com is not known", []})
    end.

%% The OTP applications in the zip of beam.com: #{Name => Info}.
base_apps(Root) ->
    LibDir = filename:join(Root, "lib"),
    {ok, Dirs} = file:list_dir(LibDir),
    maps:from_list(
      [{Name, #{vsn => Vsn, dir => filename:join(LibDir, Dir),
                props => Props}}
       || Dir <- Dirs,
          {Name, Vsn} <- [split_dir(Dir)], Vsn =/= none,
          {ok, [{application, _, Props}]}
              <- [file:consult(filename:join([LibDir, Dir, "ebin",
                                              atom_to_list(Name) ++ ".app"]))]]).

%% "NAME-VSN": the version starts at the first "-" before a digit, so a
%% version can have a "-" ("phoenix-1.9.0-dev", "ecto-3.0.0-rc.1"). With no
%% digit after a "-", the version starts at the last "-".
split_dir(Dir) ->
    case re:run(Dir, "^(.+?)-([0-9].*)$", [{capture, all_but_first, list}, unicode]) of
        {match, [Name, Vsn]} -> {list_to_atom(Name), Vsn};
        nomatch ->
            case string:split(Dir, "-", trailing) of
                [Name, Vsn] -> {list_to_atom(Name), Vsn};
                _ -> {list_to_atom(Dir), none}
            end
    end.

%% One .erl file with main/1.
script(File) ->
    case filename:extension(File) of
        ".erl" -> erl_script(File);
        Ext when Ext =:= ".ex"; Ext =:= ".exs" -> elixir_script(File);
        _ -> throw({error, "~ts: not a .erl, .ex or .exs file, or a directory", [File]})
    end.

%% One Elixir file (beam_com_elixir): the modules of the file, and the
%% one that exports main/1 runs. The application takes the name of the
%% file.
elixir_script(File) ->
    #{beams := Beams, main := Main} = beam_com_elixir:script(File),
    Name = list_to_atom(filename:rootname(filename:basename(File))),
    Props = [{description, atom_to_list(Name)},
             {vsn, ?DEFAULT_VSN},
             {modules, [M || {M, _} <- Beams]},
             {registered, []},
             {applications, [kernel, stdlib, elixir, beam_com_script]},
             {mod, {beam_com_script, Main}}],
    #{name => Name, vsn => ?DEFAULT_VSN, props => Props, beams => Beams,
      priv => [], priv_exec => [], config => [], script => true}.

erl_script(File) ->
    filelib:is_regular(File)
        orelse throw({error, "~ts: no such file", [File]}),
    {Mod, Beam} = compile(File, [report_warnings]),
    lists:member({main, 1}, exports(Beam))
        orelse throw({error, "~ts: main/1 is not exported", [File]}),
    Props = [{description, atom_to_list(Mod)},
             {vsn, ?DEFAULT_VSN},
             {modules, [Mod]},
             {registered, []},
             {applications, [kernel, stdlib, beam_com_script]},
             {mod, {beam_com_script, Mod}}],
    #{name => Mod, vsn => ?DEFAULT_VSN, props => Props,
      beams => [{Mod, Beam}], priv => [], priv_exec => [], config => [],
      script => true}.

%% An application directory.
app_dir(Dir) ->
    app_dir(Dir, #{}).

%% Options: vsn (the version of a Hex package, which wins over the one
%% of the .app file) and dep (a dependency: warnings are not errors).
app_dir(Dir, Options) ->
    case maps:get(tool, Options, tool(Dir, #{})) of
        mix -> mix_dir(Dir, Options);
        rebar -> rebar_dir(Dir, Options)
    end.

rebar_dir(Dir, Options) ->
    {Name, Props0} = app_file(Dir),
    ErlOpts = case Options of
                  #{dep := true} -> erl_opts(Dir) -- [warnings_as_errors];
                  _ -> erl_opts(Dir)
              end,
    Gen = temp_dir("gen"),
    Beams = try
                Generated = generate(Dir, Gen),
                Includes = [{i, filename:join(Dir, "include")},
                            {i, filename:join(Dir, "src")},
                            {i, Gen}],
                Sources = filelib:wildcard(filename:join([Dir, "src", "**", "*.erl"]))
                    ++ Generated,
                %% The warnings of a dependency are not shown (as rebar3).
                Report = case Options of
                             #{dep := true} -> [];
                             _ -> [report_warnings]
                         end,
                compile_all(Sources, Report ++ Includes ++ ErlOpts)
            after
                file:del_dir_r(Gen)
            end,
    Vsn = case {Options, proplists:get_value(vsn, Props0)} of
              {#{vsn := PkgVsn}, _} -> PkgVsn;
              {_, V} when is_list(V) -> V;
              _ -> ?DEFAULT_VSN
          end,
    %% systools needs these keys. A minimal .app.src may not have them.
    Defaults = [{description, atom_to_list(Name)}, {registered, []},
                {applications, [kernel, stdlib]}],
    Props1 = Props0 ++ [D || {K, _} = D <- Defaults,
                             not lists:keymember(K, 1, Props0)],
    Props = lists:keystore(vsn, 1,
                           lists:keystore(modules, 1, Props1,
                                          {modules, [M || {M, _} <- Beams]}),
                           {vsn, Vsn}),
    PrivDir = filename:join(Dir, "priv"),
    {Priv0, PrivExec} = priv_files(PrivDir),
    Priv = lists:ukeymerge(1, lists:ukeysort(1, beam_com_cc:nifs(Name, Dir, Options)),
                           lists:ukeysort(1, Priv0)),
    Config = [{File, Data}
              || File <- ["sys.config", "vm.args"],
                 {ok, Data} <- [file:read_file(
                                  filename:join([Dir, "config", File]))]],
    #{name => Name, vsn => Vsn, props => Props, beams => Beams,
      priv => Priv, priv_exec => PrivExec, config => Config, script => false}.

%% The Hex packages of rebar.config (beam_com_hex), compiled in order.
deps(Dir, LibDir, Tool) ->
    [install_dep(Name, PkgDir, app_dir(PkgDir, #{vsn => Vsn, dep => true}))
     || #{name := Name, vsn := Vsn, dir := PkgDir} <- fetch(Dir, LibDir, Tool)].

%% One compiled package: written to its directory (ebin/ with the .app
%% file), with its ebin/ in the code path, for the parse transforms and
%% the include_lib of the packages and of the program that come after
%% it. Its application is loaded, as Mix loads the applications of the
%% deps before it compiles a package: the code of a package can read
%% Application.spec/2 of a dep when it compiles (reverse_proxy_plug
%% reads the version of req).
install_dep(Name, PkgDir, #{props := Props, beams := Beams} = App) ->
    Ebin = filename:join(PkgDir, "ebin"),
    ok = filelib:ensure_path(Ebin),
    write_file(filename:join(Ebin, atom_to_list(Name) ++ ".app"),
               io_lib:format("~tp.~n", [{application, Name, Props}])),
    [write_file(filename:join(Ebin, atom_to_list(M) ++ ".beam"), B)
     || {M, B} <- Beams],
    true = code:add_patha(Ebin),
    case application:load({application, Name, Props}) of
        ok -> ok;
        {error, {already_loaded, _}} -> ok
    end,
    App#{dir => PkgDir}.

fetch(Dir, LibDir, Tool) ->
    case Tool =:= mix of
        true ->
            #{deps := Deps} = beam_com_elixir:mix_project(Dir),
            beam_com_hex:fetch(Dir, LibDir, Deps, mix);
        false ->
            beam_com_hex:fetch(Dir, LibDir)
    end.

%% A Mix project (beam_com_elixir): the Erlang files of erlc_paths, then
%% the Elixir files of elixirc_paths, which can call them. The .app file
%% is made as Mix makes it: the applications are kernel, stdlib, elixir,
%% the extra_applications and the deps (or :applications of
%% application/0), with the :mod, :env and :registered of application/0.
mix_dir(Dir, Options) ->
    #{app := Name, version := Vsn0, runtime_deps := DepApps, elixirc_paths := ExPaths,
      erlc_paths := ErlPaths, erlc_options := ErlcOpts, application := AppConf}
        = beam_com_elixir:mix_project(Dir),
    Vsn = maps:get(vsn, Options, Vsn0),
    %% NAME-VSN/ebin, as in Mix: code:priv_dir/1 then finds the
    %% application while its code compiles (vix loads its NIF then).
    Top = temp_dir("mix"),
    AppTop = filename:join(Top, lists:flatten(io_lib:format("~ts-~ts", [Name, Vsn]))),
    Out = filename:join(AppTop, "ebin"),
    ok = filelib:ensure_path(Out),
    %% The priv directory of the source, as Mix makes it in the build
    %% path: code can read a file of priv while it compiles (the mix
    %% task rustler.new of rustler reads its templates then).
    copy_priv(filename:join(Dir, "priv"), filename:join(AppTop, "priv")),
    %% The NIF files of the package in beam.com (beam_com_make), in its
    %% priv directory before its code compiles: vix loads its NIF then.
    NifFiles = case beam_com_make:nif_files(Name, Vsn) of
                   [] -> beam_com_cc:nifs(Name, Dir, Options);
                   Found -> Found
               end,
    [begin
         P = filename:join([AppTop, "priv", F]),
         ok = filelib:ensure_dir(P),
         ok = file:write_file(P, D)
     end || {F, D} <- NifFiles],
    %% A package of elixir_make with a precompiled NIF and no NIF in
    %% beam.com: its precompiled NIF, before its code compiles (vix calls
    %% its NIF then), as the compiler elixir_make of Mix gets it.
    NifFiles =:= [] andalso elixir_make(Name, Dir, filename:join(AppTop, "priv"), Options),
    true = code:add_patha(Out),
    {Beams, Made} = try
                Report = case Options of
                             #{dep := true} -> [];
                             _ -> [report_warnings]
                         end,
                Includes = [{i, filename:join(Dir, "include")}]
                    ++ [{i, filename:join(Dir, P)} || P <- ErlPaths],
                ErlFiles = lists:append([filelib:wildcard(filename:join([Dir, P, "**", "*.erl"]))
                                         || P <- ErlPaths]),
                ErlBeams = compile_all(ErlFiles, Report ++ Includes ++ ErlcOpts),
                [write_file(filename:join(Out, atom_to_list(M) ++ ".beam"), B)
                 || {M, B} <- ErlBeams],
                ExFiles = lists:append([filelib:wildcard(filename:join([Dir, P, "**", "*.ex"]))
                                        || P <- ExPaths]),
                ExBeams = beam_com_elixir:in_project(
                            Dir, fun() -> beam_com_elixir:compile(ExFiles, Out, Dir) end),
                %% The files in the priv directory of the application
                %% after the compile: the NIF files of beam.com, the
                %% precompiled NIF of elixir_make, and the files that the
                %% code wrote while it compiled (the precompiled NIF that
                %% rustler_precompiled gets, beam_com_rustler).
                {ErlBeams ++ ExBeams, priv_files(filename:join(AppTop, "priv"))}
            after
                code:del_path(Out),
                file:del_dir_r(Top),
                %% The package rustler replaces the module Rustler of
                %% beam.com while it compiles.
                beam_com_rustler:own_rustler()
            end,
    Get = fun(K, D) -> proplists:get_value(K, AppConf, D) end,
    {Apps, Optional} = app_names(case Get(applications, undefined) of
                                     undefined -> Get(extra_applications, []) ++ DepApps;
                                     Explicit -> Explicit
                                 end),
    Props = [{description, atom_to_list(Name)},
             {vsn, Vsn},
             {modules, [M || {M, _} <- Beams]},
             {registered, Get(registered, [])},
             {applications, lists:usort([kernel, stdlib, elixir] ++ Apps)},
             {included_applications, Get(included_applications, [])},
             {env, Get(env, [])}]
        ++ [{optional_applications, lists:usort(Optional)} || Optional =/= []]
        ++ [{mod, M} || M <- [Get(mod, undefined)], M =/= undefined],
    PrivDir = filename:join(Dir, "priv"),
    {Priv0, PrivExec0} = priv_files(PrivDir),
    %% A package with NIF files in beam.com (a NIF library in
    %% WebAssembly, or native NIF objects), or a precompiled NIF: the
    %% files of the priv directory of the application, as the make of
    %% beam.com copies them. A file of the source wins.
    {MadePriv, MadeExec} = Made,
    Priv = lists:foldl(fun({N, _} = F, Acc) ->
                               case lists:keymember(N, 1, Acc) of
                                   true -> Acc;
                                   false -> Acc ++ [F]
                               end
                       end, Priv0, MadePriv ++ NifFiles),
    PrivExec = lists:usort(PrivExec0 ++ [N || N <- MadeExec, not lists:keymember(N, 1, Priv0)]),
    Config = case maps:get(dep, Options, false) of
                 true -> [];
                 false -> [{"sys.config", C} || C <- [beam_com_elixir:sys_config(Dir)], C =/= none]
             end,
    #{name => Name, vsn => Vsn, props => Props, beams => Beams,
      priv => Priv, priv_exec => PrivExec, config => Config, script => false}.

%% The applications of :applications or :extra_applications of mix.exs:
%% each one an atom, or {App, optional} or {App, required} (Elixir 1.15).
%% {Apps, Optional}: Mix writes an optional application in the
%% applications and in the optional_applications of the .app file.
app_names(List) ->
    {[case A of {N, _} -> N; N -> N end || A <- List],
     [N || {N, optional} <- List]}.

%% A copy of the files of the directory From (a priv directory) in To,
%% with their modes. Nothing when From is not a directory.
copy_priv(From, To) ->
    [begin
         Target = filename:join(To, F),
         ok = filelib:ensure_dir(Target),
         {ok, _} = file:copy(filename:join(From, F), Target),
         case file:read_file_info(filename:join(From, F)) of
             {ok, #file_info{mode = Mode}} -> _ = file:change_mode(Target, Mode);
             {error, _} -> ok
         end
     end || F <- filelib:wildcard("**", From), filelib:is_regular(filename:join(From, F))],
    ok.

%% The NIF of the dependency Name (Dir: its source) into Priv, when its
%% mix.exs has the compiler elixir_make, and beam.com links no NIF of the
%% package: the precompiled NIF (beam_com_elixir:precompiled_nif/2), else
%% the library that the make in beam.com makes (beam_com_cc). The same
%% make is for a package with a Makefile and its own compiler in mix.exs.
%% A failure gives a warning: the module of the NIF then fails at its
%% load, with the error of load_nif/2. After a failed download with no
%% library of the make, Name is in missing_nifs/0.
elixir_make(Name, Dir, Priv, #{dep := true} = Options) ->
    Config = beam_com_elixir:mix_config(Dir),
    Compilers = proplists:get_value(compilers, Config, []),
    Linked = lists:keymember(Name, 1, beam_com_make:linked_nifs()),
    case is_list(Compilers) andalso lists:member(elixir_make, Compilers) of
        _ when Linked; Compilers =:= [] ->
            ok;
        true ->
            case beam_com_elixir:precompiled_nif(Dir, Priv) of
                ok ->
                    ok;
                none ->
                    _ = make_nif(Name, Dir, Priv, Options),
                    ok;
                {Error, Text} ->
                    io:format(standard_error, "~ts: warning: ~p: no precompiled NIF: ~ts~n",
                              [beam_com:name(), Name, Text]),
                    case make_nif(Name, Dir, Priv, Options) of
                        [] when Error =:= download ->
                            missing_nif(Name);
                        _ ->
                            ok
                    end
            end;
        false ->
            _ = beam_com_elixir:has_c_makefile(Dir) andalso make_nif(Name, Dir, Priv, Options),
            ok
    end;
elixir_make(_Name, _Dir, _Priv, _Options) ->
    ok.

%% The names of the libraries that the make in beam.com made, in Priv.
make_nif(Name, Dir, Priv, Options) ->
    case os:getenv("BEAM_COM_CC") =/= "0" andalso beam_com_elixir:make_config(Dir) of
        #{} = What ->
            [begin
                 P = filename:join(Priv, F),
                 ok = filelib:ensure_dir(P),
                 ok = file:write_file(P, D),
                 F
             end || {F, D} <- beam_com_cc:nifs(Name, Dir, Options#{make => What})];
        _ ->
            []
    end.

app_file(Dir) ->
    Files = filelib:wildcard(filename:join([Dir, "src", "*.app.src"]))
        ++ filelib:wildcard(filename:join([Dir, "ebin", "*.app"])),
    case Files of
        [File | _] ->
            case file:consult(File) of
                {ok, [{application, Name, Props}]} -> {Name, Props};
                _ -> throw({error, "~ts: not an application file", [File]})
            end;
        [] ->
            throw({error, "~ts: no src/*.app.src or ebin/*.app", [Dir]})
    end.

%% The erl_opts of a rebar.config, when there is one.
erl_opts(Dir) ->
    case file:consult(filename:join(Dir, "rebar.config")) of
        {ok, Terms} -> proplists:get_value(erl_opts, Terms, []);
        _ -> []
    end.

%% The source files that are made from other files, into the directory
%% Gen: parsers (.yrl, yecc), scanners (.xrl, leex) and ASN.1 modules
%% (.asn1 and .asn in asn1/ or src/, asn1ct, with the BER encoding). A
%% .yrl or .xrl file with an .erl file of the same name next to it is left
%% out: the .erl file is used (rebar3 writes it there). The result is the
%% list of the .erl files in Gen.
generate(Dir, Gen) ->
    ok = filelib:ensure_path(Gen),
    Src = filename:join(Dir, "src"),
    Made = fun(File) -> filelib:is_regular(filename:rootname(File) ++ ".erl") end,
    Yrl = [F || F <- filelib:wildcard(filename:join([Src, "**", "*.yrl"])), not Made(F)],
    Xrl = [F || F <- filelib:wildcard(filename:join([Src, "**", "*.xrl"])), not Made(F)],
    Asn = lists:append([filelib:wildcard(filename:join(D, "*." ++ Ext))
                        || D <- [filename:join(Dir, "asn1"), Src],
                           Ext <- ["asn1", "asn"]]),
    [yecc(F, Gen) || F <- Yrl],
    [leex(F, Gen) || F <- Xrl],
    [asn1(F, Gen) || F <- Asn],
    filelib:wildcard(filename:join(Gen, "*.erl")).

yecc(File, Gen) ->
    Out = filename:join(Gen, filename:basename(File, ".yrl") ++ ".erl"),
    case yecc:file(File, [{parserfile, Out}, report_errors, report_warnings]) of
        {ok, _} -> ok;
        {ok, _, _} -> ok;
        _ -> throw({error, "~ts: yecc failed", [File]})
    end.

leex(File, Gen) ->
    Out = filename:join(Gen, filename:basename(File, ".xrl") ++ ".erl"),
    case leex:file(File, [{scannerfile, Out}, report_errors, report_warnings]) of
        {ok, _} -> ok;
        {ok, _, _} -> ok;
        _ -> throw({error, "~ts: leex failed", [File]})
    end.

%% asn1ct names the .erl and .hrl files after the file (pair.asn1:
%% pair.erl), but the module after the ASN.1 module ('Pair'), and the
%% .erl file includes "Pair.hrl". The files are renamed after the module.
asn1(File, Gen) ->
    case asn1ct:compile(File, [noobj, ber, {outdir, Gen}, {i, Gen}]) of
        ok -> ok;
        _ -> throw({error, "~ts: the ASN.1 compiler failed", [File]})
    end,
    Base = filename:join(Gen, filename:rootname(filename:basename(File))),
    {ok, Source} = file:read_file(Base ++ ".erl"),
    {match, [Module]} = re:run(Source, "^-module\\('?([^')]+)'?\\)\\.",
                               [multiline, {capture, all_but_first, list}]),
    New = filename:join(Gen, Module),
    case New =:= Base of
        true -> ok;
        false ->
            ok = file:rename(Base ++ ".erl", New ++ ".erl"),
            ok = file:rename(Base ++ ".hrl", New ++ ".hrl")
    end.

%% A new directory for temporary files, in TMPDIR (or /tmp).
temp_dir(What) ->
    Base = hd([D || V <- ["TMPDIR", "TMP", "TEMP"],
                    D <- [os:getenv(V)], D =/= false, D =/= ""] ++ ["/tmp"]),
    new_dir(Base, "beam_com_" ++ What ++ "_").

%% A new directory in Parent, with a random name, that only this user
%% can use. The build puts code of the program in it, and /tmp is
%% shared: the directory must not exist before (another user could have
%% made it), so make_dir/1 must make it.
new_dir(Parent, Prefix) ->
    Dir = filename:join(Parent, Prefix ++ binary_to_list(
                                           binary:encode_hex(crypto:strong_rand_bytes(12), lowercase))),
    case file:make_dir(Dir) of
        ok ->
            _ = file:change_mode(Dir, 8#700),
            Dir;
        {error, Reason} ->
            throw({error, "~ts: ~ts", [Dir, file:format_error(Reason)]})
    end.

%% Compile the files of one application. The modules that other files
%% of it name as a behaviour or a parse transform are compiled first and
%% put in the code path, as rebar3 does, so that the compiler checks the
%% callbacks and can run the parse transforms.
compile_all(Files, Opts) ->
    Needed = lists:usort(lists:append([first_names(F) || F <- Files])),
    {First, Rest} = lists:partition(
                      fun(F) -> lists:member(filename:basename(F, ".erl"), Needed) end, Files),
    case First of
        [] ->
            [compile(F, Opts) || F <- Files];
        _ ->
            Ebin = temp_dir("first"),
            ok = filelib:ensure_path(Ebin),
            true = code:add_patha(Ebin),
            try
                FirstBeams = [compile(F, Opts) || F <- First],
                [write_file(filename:join(Ebin, atom_to_list(M) ++ ".beam"), B)
                 || {M, B} <- FirstBeams],
                FirstBeams ++ [compile(F, Opts) || F <- Rest]
            after
                %% The compiler loads the behaviours (for the callbacks)
                %% and the parse transforms; they must not stay loaded.
                [begin code:purge(M), code:delete(M), code:purge(M) end
                 || {M, File} <- code:all_loaded(), is_list(File),
                    lists:prefix(Ebin, File)],
                code:del_path(Ebin),
                file:del_dir_r(Ebin)
            end
    end.

%% The modules that a file names in -behaviour, -behavior or
%% {parse_transform, M}.
first_names(File) ->
    {ok, Text} = file:read_file(File),
    Re = "(?:^-behaviou?r\\(\\s*'?([A-Za-z0-9_@]+)'?\\s*\\)|parse_transform\\s*,\\s*'?([A-Za-z0-9_@]+))",
    case re:run(Text, Re, [global, multiline, {capture, all_but_first, list}]) of
        {match, Ms} -> [N || M <- Ms, N <- M, N =/= ""];
        nomatch -> []
    end.

%% deterministic: the beam has the base name of its source, not its path
%% (a new temporary directory for each build of a dep). Thus two builds of
%% the same code give the same bytes, also on two computers.
compile(File, Opts) ->
    case compile:file(File, [binary, report_errors, deterministic | Opts]) of
        {ok, Mod, Beam} -> {Mod, Beam};
        {ok, Mod, Beam, _Warnings} -> {Mod, Beam};
        _ -> throw({error, "~ts: compilation failed", [File]})
    end.

exports(Beam) ->
    {ok, {_, [{exports, Exports}]}} = beam_lib:chunks(Beam, [exports]),
    Exports.

imports(Beam) ->
    {ok, {_, [{imports, Imports}]}} = beam_lib:chunks(Beam, [imports]),
    lists:usort([M || {M, _, _} <- Imports]).

%% The OTP applications of the release: the applications that the
%% program names, the applications of the modules that it calls, the
%% applications of the -a options, and all the applications that these
%% need.
select_apps(#{name := Name, props := Props, beams := Beams}, Extra, Base) ->
    Own = [M || {M, _} <- Beams],
    Index = maps:from_list(
              [{M, A} || A := #{props := P} <- Base, A =/= Name,
                         M <- proplists:get_value(modules, P, [])]),
    Imports = [{Mod, M} || {Mod, Beam} <- Beams, M <- imports(Beam),
                           not lists:member(M, Own)],
    Called = [maps:get(M, Index) || {_, M} <- Imports, is_map_key(M, Index)],
    %% A call to a module that is nowhere fails at run time (undef).
    Preloaded = erlang:pre_loaded(),
    [io:format(standard_error,
               "~ts: warning: ~p calls ~p, which is not in ~ts~n",
               [beam_com:name(), Mod, M, beam_com:name()])
     || {Mod, M} <- lists:usort(Imports), not is_map_key(M, Index),
        not lists:member(M, Preloaded)],
    Roots = [kernel, stdlib] ++ deps(Props, Base) ++ Extra ++ Called,
    closure(lists:usort(Roots) -- [Name], Base, Name, []).

deps(Props) ->
    proplists:get_value(applications, Props, [])
        ++ proplists:get_value(included_applications, Props, []).

%% deps/1 without the optional applications that are not in Base: the
%% application starts without them, as OTP starts it.
deps(Props, Base) ->
    deps(Props) -- [A || A <- proplists:get_value(optional_applications, Props, []),
                         not is_map_key(A, Base)].

closure([], _Base, _Name, Done) ->
    lists:reverse(Done);
closure([App | Rest], Base, Name, Done) ->
    case lists:member(App, Done) of
        true ->
            closure(Rest, Base, Name, Done);
        false ->
            case Base of
                #{App := #{props := Props}} ->
                    closure((deps(Props, Base) -- [Name]) ++ Rest, Base, Name,
                            [App | Done]);
                _ ->
                    throw({error, "the application ~p is not in beam.com",
                           [App]})
            end
    end.

%% The files of the program application in the zip.
%% The beams are stripped, as "mix release" strips them (strip/1): the
%% compile info and the debug info have the paths of the build (a new
%% temporary directory each time). Thus a second build of the same code
%% gives the same bytes, and the reload of a running program
%% (beam_com_reload) reads only the beams that changed.
app_files(#{name := Name, vsn := Vsn, props := Props, beams := Beams,
            priv := Priv}) ->
    Dir = "lib/" ++ atom_to_list(Name) ++ "-" ++ Vsn,
    [{Dir ++ "/ebin/" ++ atom_to_list(Name) ++ ".app",
      io_lib:format("~tp.~n", [{application, Name, Props}])}]
        ++ [{Dir ++ "/ebin/" ++ atom_to_list(M) ++ ".beam", strip(Beam)}
            || {M, Beam} <- Beams]
        ++ [{Dir ++ "/priv/" ++ File, Data} || {File, Data} <- Priv].

%% Make the boot script with systools, and the files of releases/.
release(#{name := Name0, vsn := Vsn, props := Props, beams := Beams,
          config := Config}, Apps, Base, Tmp, Root) ->
    Name = atom_to_list(Name0),
    AppDir = filename:join([Tmp, "lib", Name ++ "-" ++ Vsn]),
    Ebin = filename:join(AppDir, "ebin"),
    ok = filelib:ensure_path(Ebin),
    write_file(filename:join(Ebin, Name ++ ".app"),
               io_lib:format("~tp.~n", [{application, Name0, Props}])),
    [write_file(filename:join(Ebin, atom_to_list(M) ++ ".beam"), Beam)
     || {M, Beam} <- Beams],
    ErtsVsn = erlang:system_info(version),
    %% beam_com_script starts first: it makes the priv directories that
    %% other applications use when they start.
    First = [A || A <- [kernel, stdlib, beam_com_script], lists:member(A, Apps)],
    Rel = {release, {Name, Vsn}, {erts, ErtsVsn},
           [{A, maps:get(vsn, maps:get(A, Base))} || A <- First ++ (Apps -- First)]
           ++ [{Name0, Vsn}]},
    RelText = io_lib:format("~tp.~n", [Rel]),
    RelFile = filename:join(Tmp, Name),
    write_file(RelFile ++ ".rel", RelText),
    Path = [filename:join(maps:get(dir, maps:get(A, Base)), "ebin")
            || A <- Apps] ++ [Ebin],
    case systools:make_script(RelFile,
                              [{path, Path}, {outdir, Tmp}, silent,
                               no_warn_sasl,
                               {variables, [{"ROOT", Root}]}]) of
        ok -> ok;
        {ok, _, _Warnings} -> ok;
        {error, Mod, Error} ->
            throw({error, "systools: ~ts", [Mod:format_error(Error)]})
    end,
    %% The program application is in the temporary directory. In the
    %% executable it is in /zip, as the others.
    {ok, [Script]} = file:consult(RelFile ++ ".script"),
    Boot = term_to_binary(relocate(Script, Tmp)),
    Dir = "releases/" ++ Vsn ++ "/",
    VmArgs = proplists:get_value("vm.args", Config, <<"-noshell\n">>),
    [{Dir ++ "start.boot", Boot},
     {Dir ++ Name ++ ".rel", RelText},
     {Dir ++ "vm.args", VmArgs}]
        ++ [{Dir ++ "sys.config", Data}
            || {"sys.config", Data} <- Config]
        ++ [{"releases/start_erl.data", [ErtsVsn, " ", Vsn, "\n"]}].

relocate(Term, Tmp) when is_tuple(Term) ->
    list_to_tuple(relocate(tuple_to_list(Term), Tmp));
relocate(Term, Tmp) when is_list(Term) ->
    case io_lib:char_list(Term) andalso lists:prefix(Tmp ++ "/", Term) of
        true -> "$ROOT" ++ lists:nthtail(length(Tmp), Term);
        false -> [relocate(T, Tmp) || T <- Term]
    end;
relocate(Term, _Tmp) ->
    Term.

%% Add the directory entries of the new files.
with_dirs(Files) ->
    Dirs = lists:usort([D || {Name, _} <- Files, D <- parents(Name)]),
    [{D, <<>>} || D <- Dirs] ++ Files.

parents(Name) ->
    Parts = lists:droplast(string:split(Name, "/", all)),
    [lists:flatten(lists:join("/", lists:sublist(Parts, N))) ++ "/"
     || N <- lists:seq(1, length(Parts))].

%% A program does not need the docs and the debug information of the
%% code. The beam files of Elixir in beam.com have docs (for h/1), and a
%% custom build can keep the debug information of OTP and Elixir
%% (DEBUG_INFO=1) and the docs of OTP (OTP_DOCS=1) in scripts/steps.sh.
%% For the applications of the zip whose code has docs or debug
%% information (the first beam file tells), the program gets the beam
%% files without them, in place of the entries of the zip, as "mix
%% release" strips them (strip_beams): it keeps the chunks that the loader
%% uses, the line numbers and the attributes, and does not compress the
%% file. step_bundle of scripts/steps.sh strips the code of OTP with the
%% same chunks.
without_docs(Apps, Base, Root) ->
    lists:append([app_without_docs(A, maps:get(vsn, maps:get(A, Base)), Root)
                  || A <- Apps]).

app_without_docs(App, Vsn, Root) ->
    Dir = atom_to_list(App) ++ "-" ++ Vsn,
    Files = lists:sort(filelib:wildcard(filename:join([Root, "lib", Dir, "ebin", "*.beam"]))),
    case Files =/= [] andalso has_extra(hd(Files)) of
        false -> [];
        true ->
            [begin
                 {ok, Beam} = read_file(F),
                 {"lib/" ++ Dir ++ "/ebin/" ++ filename:basename(F), strip(Beam)}
             end || F <- Files]
    end.

strip(Beam) ->
    Keep = ["Atom", "AtU8", "Attr", "Code", "StrT", "ImpT", "ExpT", "FunT",
            "LitT", "Line", "Type", "Meta", "Recs"],
    {ok, {_, Chunks}} = beam_lib:chunks(Beam, Keep, [allow_missing_chunks]),
    {ok, Stripped} = beam_lib:build_module([C || {_, Data} = C <- Chunks, is_binary(Data)]),
    Stripped.

%% The beam file has docs or debug information. A module that the
%% compiler compiled without debug_info has a small Dbgi chunk with no
%% code in it: {debug_info_v1, Backend, {none, Options}}.
has_extra(File) ->
    {ok, Beam} = read_file(File),
    case beam_lib:chunks(Beam, ["Docs", "Dbgi"], [allow_missing_chunks]) of
        {ok, {_, [{"Docs", Docs}, {"Dbgi", Dbgi}]}} ->
            is_binary(Docs) orelse (is_binary(Dbgi) andalso has_code(Dbgi));
        _ ->
            false
    end.

has_code(Dbgi) ->
    try binary_to_term(Dbgi) of
        {debug_info_v1, _, {none, _}} -> false;
        _ -> true
    catch
        error:badarg -> true
    end.

%% The entries of beam.com that the new executable keeps: everything
%% except the releases, .args, and the applications that the release
%% does not use. Of the applications, only ebin/ and priv/ are needed.
%% Each program keeps lib/beam_com_reload, the reload of new code that
%% beam.com starts (docs/PROGRAMS.md). The libraries of the NIFs (nif/)
%% stay only when NifLibs is true, and only nif/macos/ when it is macos
%% (nif_libs/2).
keep(Apps, Base, NifLibs) ->
    Dirs = ["lib/" ++ atom_to_list(A) ++ "-" ++ maps:get(vsn, maps:get(A, Base))
            ++ "/" || A <- Apps],
    fun("lib/") -> true;
       ("lib/beam_com_reload/" ++ _) -> true;
       ("lib/" ++ _ = Name) ->
            lists:any(fun(Dir) -> keep_app_file(Dir, Name) end, Dirs);
       ("nif/") -> NifLibs =/= false;
       ("nif/macos/" ++ _) -> NifLibs =/= false;
       ("nif/" ++ _) -> NifLibs =:= true;
       ("releases/" ++ _) -> false;
       (".args") -> false;
       (".allow") -> false;
       (".programs") -> false;
       (_) -> true
    end.

%% The program keeps the libraries of nif/ of the zip of beam.com: a
%% program of "beam.com INPUT" (the option nif_libs of beam_com:run/1)
%% can load a NIF from a file at run time, as a dependency of
%% Mix.install/2. A program of -o keeps them when a shared object of Linux
%% of its files needs libstdc++.so.6, and its folder does not have one.
%% The loader of the NIFs of Linux then takes the libstdc++.so.6 of
%% nif/CPU (c_src/cosmo/beam_com_nif_so.c). Else macos when a file is a
%% dylib of macOS for arm64: only nif/macos/ stays, the helper dylib of
%% dyld (c_src/cosmo/beam_com_nif_macho.c). Else false.
nif_libs(_Files, #{nif_libs := true}) ->
    true;
nif_libs(Files, _Opts) ->
    nif_libs(Files).

nif_libs(Files) ->
    Lib = "libstdc++.so.6",
    Own = [filename:dirname(P) || {P, _} <- Files, is_list(P), filename:basename(P) =:= Lib],
    Cxx = lists:any(fun({P, D}) when is_list(P) ->
                            Name = filename:basename(P),
                            Name =/= Lib andalso so_name(Name)
                                andalso not lists:member(filename:dirname(P), Own)
                                andalso needs_lib(iolist_to_binary(D), list_to_binary(Lib));
                       (_) ->
                            false
                    end, Files),
    Dylib = lists:any(fun({P, D}) when is_list(P) -> arm64_dylib(iolist_to_binary(D));
                         (_) -> false
                      end, Files),
    if Cxx -> true;
       Dylib -> macos;
       true -> false
    end.

%% A Mach-O dylib for arm64: MH_MAGIC_64, CPU_TYPE_ARM64 and MH_DYLIB.
arm64_dylib(<<16#feedfacf:32/little, 16#0100000c:32/little, _:32, 6:32/little, _/binary>>) ->
    true;
arm64_dylib(_) ->
    false.

%% NAME.so, or NAME.so.N with numbers.
so_name(Name) ->
    re:run(Name, "\\.so(\\.[0-9]+)*$", [{capture, none}, unicode]) =:= match.

needs_lib(<<16#7f, "ELF", _/binary>> = Bin, Lib) ->
    binary:match(Bin, Lib) =/= nomatch;
needs_lib(_, _) ->
    false.

keep_app_file(Dir, Name) ->
    case lists:prefix(Dir, Name) of
        true ->
            Rest = lists:nthtail(length(Dir), Name),
            Rest =:= "" orelse lists:prefix("ebin/", Rest)
                orelse lists:prefix("priv/", Rest);
        false ->
            false
    end.

read_file(File) ->
    case file:read_file(File) of
        {ok, Bin} -> {ok, Bin};
        {error, Reason} ->
            throw({error, "~ts: ~ts", [File, file:format_error(Reason)]})
    end.

%% The output file: a new file next to it, then a rename. The rename
%% replaces a link at Output, and does not write through it.
write_output(Output, Data, Mode) ->
    New = filename:join(filename:dirname(Output),
                        "." ++ filename:basename(Output) ++ "." ++
                            binary_to_list(binary:encode_hex(crypto:strong_rand_bytes(8), lowercase))),
    case file:open(New, [write, exclusive, raw, binary]) of
        {ok, F} ->
            try
                ok = file:write(F, Data)
            after
                file:close(F)
            end;
        {error, Reason} ->
            throw({error, "~ts: ~ts", [New, file:format_error(Reason)]})
    end,
    _ = file:change_mode(New, Mode),
    case file:rename(New, Output) of
        ok -> ok;
        {error, Reason2} ->
            _ = file:delete(New),
            throw({error, "~ts: ~ts", [Output, file:format_error(Reason2)]})
    end.

write_file(File, Data) ->
    case file:write_file(File, Data) of
        ok -> ok;
        {error, Reason} ->
            throw({error, "~ts: ~ts", [File, file:format_error(Reason)]})
    end.
