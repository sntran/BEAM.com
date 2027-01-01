%% The NIFs of Rust (Rustler) in beam.com, for the tools of Elixir.
%%
%% A package with a NIF of Rust uses Rustler, or rustler_precompiled. The
%% NIF of some of these packages is linked into beam.com (EXTRA_NIFS,
%% build_rust_nif in scripts/steps.sh), and ERTS finds a static NIF by the
%% name of its module. So these packages need no cargo and no download:
%%
%%   - force_build/1 (at the start of a tool of Elixir) makes
%%     rustler_precompiled "build" each crate with Rustler. A precompiled
%%     NIF is a native library, which beam.com cannot load. It sets the
%%     environment variable RUSTLER_PRECOMPILED_FORCE_BUILD_ALL, not the
%%     application env force_build_all: use RustlerPrecompiled reads that
%%     key with Application.compile_env/3, and a release whose sys.config
%%     does not set it then stops at boot. A value from the variable (the
%%     default of compile_env/3) is not recorded. On FreeBSD, OpenBSD and
%%     NetBSD, and on macOS on x86_64, it also sets the target of Linux
%%     for the precompiled NIFs (linux_target/0).
%%   - Without the package rustler, the module Rustler of beam.com
%%     ('Elixir.Rustler') gives the module of the NIF an on_load function
%%     that loads the linked NIF (using/1 and config/3). This function
%%     calls no module of beam.com: a program or a release of Mix has
%%     none. Its module Rustler.Compiler ('Elixir.Rustler.Compiler') is
%%     for a package that calls compile_crate/3 itself.
%%   - A crate of rustler_precompiled that is not linked and has no
%%     native NIF objects in beam.com: config/2 gets the precompiled NIF
%%     as rustler_precompiled does with no force_build. The options of
%%     "use RustlerPrecompiled" that it does not give to "use Rustler"
%%     (base_url, version, targets, nif_versions) come from the metadata
%%     file that it writes just before (precompiled/2). The checksums
%%     come from the checksum file of the package. The file goes into
%%     priv/native of the package, and the on_load function loads it:
%%     beam.com loads a shared object of Linux, or a dylib on macOS
%%     (docs/NIFS.md). For another crate that is not linked (a crate of
%%     Rustler alone), the compilation stops with an error. With
%%     BEAM_COM_UNLINKED_NIFS=stub, the module compiles with no on_load
%%     function, and each function of the NIF fails at its first call
%%     (erlang:nif_error/1 of the module).
%%   - A crate with native NIF objects in beam.com (beam_com_make:
%%     file_nifs/0, priv/nifs/APP-VSN/native/libCRATE.ARCH.o): config/2
%%     copies the files into the priv directory of the package, when they
%%     are not there, and the on_load function loads
%%     code:priv_dir(APP)/native/libCRATE. A linked crate wins: ERTS finds
%%     a static NIF first.
%%   - With the package rustler (in the deps of the project), its module
%%     Rustler comes first in the code path. force_build/1 then sets
%%     skip_compilation? for each linked crate: Rustler runs no cargo, and
%%     load_nif/2 finds the static NIF. use Rustler reads that env with
%%     Application.compile_env/3, so the config of a release must set it
%%     too: config :APP, MODULE, skip_compilation?: true.
-module(beam_com_rustler).

-export([force_build/1, config/2, compile_crate/3, using/1, linux_target/0, platforms/1, all_platforms/0,
         own_rustler/0,
         target_platform/1, other_targets/2, platform_dir/1, no_build/3]).

-ifdef(TEST).
-export([linked/1, nif_module/2, check/3, unlinked/0, linux_target/2, metadata/1, precompiled/2,
         other_builds/3, edge_build/3]).
-endif.

%% The environment variable of rustler_precompiled that forces the build
%% of each crate with Rustler.
-define(FORCE_BUILD_ALL, "RUSTLER_PRECOMPILED_FORCE_BUILD_ALL").
%% The environment variable of the switch for a crate that is not linked:
%% "stub", or not set (an error).
-define(UNLINKED, "BEAM_COM_UNLINKED_NIFS").

%% The platforms of the precompiled NIFs in a program of -o. The build
%% of each one loads on these systems (docs/NIFS.md):
%%
%%   - x86_64-linux: each system on x86_64 (Linux, Windows, the BSDs and
%%     macOS).
%%   - aarch64-linux: Linux and Windows on aarch64.
%%   - aarch64-darwin: macOS on Apple silicon.
-define(PLATFORMS, ["x86_64-linux", "aarch64-linux", "aarch64-darwin"]).

%% The target of a precompiled NIF for the edge: a NIF library in
%% WebAssembly (docs/NIFS.md, "Rust (rustler)").
-define(EDGE_TARGET, "wasm32-wasip1").

%% The packages with a NIF of Rust that beam.com can link: the package,
%% the module of the NIF and the name of the crate.
-define(CRATES, [{rusty_csv, 'Elixir.RustyCSV.Native', <<"rustycsv">>},
                 {ex_pdfium, 'Elixir.ExPdfium.Native', <<"ex_pdfium">>}]).

%% Nifs: the linked NIFs ([{App, Vsn}], the env nifs of beam_com). The
%% env is persistent: a later load of an application keeps it. Mix
%% removes beam_com (not a dependency) from the code path before it
%% compiles. So this function loads the modules of the compilation, and
%% config/2 gets Nifs from a persistent term.
force_build(Nifs) ->
    [{module, M} = code:ensure_loaded(M)
     || M <- ['Elixir.Rustler', 'Elixir.Rustler.Compiler', ?MODULE, beam_com_make, beam_com]],
    persistent_term:put(?MODULE, Nifs),
    persistent_term:put({?MODULE, priv}, beam_com_make:priv()),
    os:putenv(?FORCE_BUILD_ALL, "true"),
    linux_target(),
    lists:foreach(
      fun({App, Module, _Crate, _Vsn}) ->
              Old = case application:get_env(App, Module) of
                        {ok, L} when is_list(L) -> L;
                        _ -> []
                    end,
              New = [{'skip_compilation?', true} | proplists:delete('skip_compilation?', Old)],
              application:set_env(App, Module, New, [{persistent, true}])
      end, linked(Nifs)).

%% On FreeBSD, OpenBSD, NetBSD and macOS on x86_64: set the target of
%% Linux for the precompiled NIFs, in the environment variables
%% TARGET_ARCH, TARGET_OS and TARGET_ABI. rustler_precompiled and the
%% cc_precompiler of elixir_make read them. The packages have no build
%% for a BSD system. The builds of macOS for x86_64 of some packages need
%% frameworks of macOS, which only dyld loads, and an Intel Mac has no
%% dyld in the process of beam.com. beam.com loads the shared objects of
%% Linux for x86_64 on these systems (docs/NIFS.md). No change on another
%% system, or when one of the variables has a value.
linux_target() ->
    Values = [os:getenv(V) || V <- ["TARGET_ARCH", "TARGET_OS", "TARGET_ABI"]],
    [os:putenv(Name, Value)
     || {Name, Value} <- linux_target(erlang:system_info(system_architecture), Values)],
    ok.

%% The variables of linux_target/0 for the system architecture Arch and
%% the values of the three variables: [{Name, Value}].
linux_target(Arch, [false, false, false]) ->
    case string:split(Arch, "-", all) of
        [Cpu, _Vendor, System | _] ->
            Bsd = lists:any(fun(B) -> lists:prefix(B, System) end,
                            ["freebsd", "openbsd", "netbsd"]),
            IntelMac = Cpu =:= "x86_64" andalso lists:prefix("darwin", System),
            case Bsd orelse IntelMac of
                true -> [{"TARGET_ARCH", Cpu}, {"TARGET_OS", "linux"}, {"TARGET_ABI", "gnu"}];
                false -> []
            end;
        _ ->
            []
    end;
linux_target(_Arch, _Values) ->
    [].

%% The modules Rustler and Rustler.Compiler of beam.com, loaded again after
%% the compile of the package rustler (a dependency of tiktoken, for
%% example) loaded the modules of the package. They compile a crate with
%% cargo, which beam.com does not have. The modules of beam.com get the
%% precompiled NIF (config/2). The builder of a plain Mix project calls
%% this function after the compile of each package (beam_com_build), and
%% Mix after the compile of each dep (beam_com_mix:compiled/0). Mix
%% removes beam_com from the code path: the directory of its modules
%% then comes from the start (force_build/1).
own_rustler() ->
    Lib = case code:lib_dir(beam_com) of
              Dir when is_list(Dir) -> Dir;
              {error, _} -> filename:dirname(persistent_term:get({?MODULE, priv},
                                                                 beam_com_make:priv()))
          end,
    Ebin = filename:join(Lib, "ebin"),
    lists:foreach(fun(M) -> own_module(M, filename:join(Ebin, M)) end,
                  ['Elixir.Rustler', 'Elixir.Rustler.Compiler']).

own_module(Module, Path) ->
    Own = Path ++ ".beam",
    case code:which(Module) =:= Own orelse not filelib:is_regular(Own) of
        true ->
            ok;
        false ->
            _ = code:purge(Module),
            {module, _} = code:load_abs(Path),
            ok
    end.

%% The precompiled NIFs that a build gets (beam_com_build): host, the
%% build of the current system only (the run of a project), or all, also
%% the builds of the other platforms of ?PLATFORMS (a program of -o). The
%% program then loads on each platform: the loader of beam.com takes the
%% build in the folder beam_com-PLATFORM beside the NIF first
%% (c_src/cosmo/beam_com_nif.c).
platforms(Which) when Which =:= host; Which =:= all ->
    persistent_term:put({?MODULE, platforms}, Which).

all_platforms() ->
    persistent_term:get({?MODULE, platforms}, host) =:= all.

%% The platform of ?PLATFORMS of a target of a package (a triple of Rust
%% such as x86_64-unknown-linux-gnu, or a target of cc_precompiler such
%% as aarch64-linux-gnu), or none. Of Linux, only the builds for glibc.
target_platform(Target) ->
    case string:split(unicode:characters_to_list(Target), "-", all) of
        [Cpu | [_ | _] = Rest] ->
            Arch = case Cpu of
                       "amd64" -> "x86_64";
                       "arm64" -> "aarch64";
                       _ -> Cpu
                   end,
            Darwin = lists:any(fun(P) -> lists:prefix("darwin", P) end, Rest),
            Linux = lists:member("linux", Rest) andalso lists:last(Rest) =:= "gnu",
            if Darwin, Arch =:= "aarch64" -> "aarch64-darwin";
               Linux, Arch =:= "x86_64"; Linux, Arch =:= "aarch64" -> Arch ++ "-linux";
               true -> none
            end;
        _ ->
            none
    end.

%% The builds that a program of -o adds to the build of the current
%% system (its platform: Host, or none): for each other platform of
%% ?PLATFORMS, the first target of Targets for it, or none.
%% [{Platform, Target | none}].
other_targets(Targets, Host) ->
    [{P, case [T || T <- Targets, target_platform(T) =:= P] of
             [T | _] -> T;
             [] -> none
         end} || P <- ?PLATFORMS, P =/= Host].

%% The folder of the build of Platform, beside the NIF of the current
%% system.
platform_dir(Platform) ->
    "beam_com-" ++ Platform.

%% The crates of ?CRATES that are linked: [{App, Module, Crate, Vsn}].
linked(Nifs) ->
    [{App, Module, Crate, Vsn} || {App, Module, Crate} <- ?CRATES,
                                  {A, Vsn} <- Nifs, A =:= App].

%% The quoted code of "use Rustler, Opts" (Opts: the quoted options).
%% Each variable has a name with the prefix beam_com_rustler_, because it
%% is a variable of the body of the module. With the config stub (a crate
%% that is not linked, and BEAM_COM_UNLINKED_NIFS=stub), the module has no
%% on_load function.
using(Opts) ->
    Code = <<"beam_com_rustler_config = :beam_com_rustler.config(__MODULE__, beam_com_rustler_opts)\n"
             "if beam_com_rustler_config != :stub do\n"
             "  @on_load :rustler_init\n"
             "  @doc false\n"
             "  def rustler_init do\n"
             "    :code.purge(__MODULE__)\n"
             "    :erlang.load_nif(\n"
             "      unquote(elem(beam_com_rustler_config, 0)),\n"
             "      unquote(elem(beam_com_rustler_config, 1))\n"
             "    )\n"
             "  end\n"
             "end\n">>,
    {'__block__', _, Body} = 'Elixir.Code':'string_to_quoted!'(Code),
    {'__block__', [], [{'=', [], [{beam_com_rustler_opts, [], nil}, Opts]} | Body]}.

%% At the compilation of the module of the NIF: {Path, LoadData}, the
%% arguments of load_nif/2 (LoadData quoted). For a crate of
%% rustler_precompiled that is not linked: the precompiled NIF
%% (precompiled/2). For another crate that is not linked: an error (a
%% RuntimeError of Elixir), or stub with BEAM_COM_UNLINKED_NIFS=stub (and
%% a warning). ERTS finds the static NIF by the name of the module, and
%% does not open the file Path.
config(Module, Opts) when is_list(Opts) ->
    App = proplists:get_value(otp_app, Opts),
    Crate = name(proplists:get_value(crate, Opts, App)),
    Nifs = persistent_term:get(?MODULE, beam_com_make:linked_nifs()),
    Linked = linked(Nifs),
    Priv = persistent_term:get({?MODULE, priv}, beam_com_make:priv()),
    Objects = [C || {A, _, _, _} = C <- linked(beam_com_make:file_nifs(Priv)),
                    not lists:keymember(A, 1, Linked)],
    Version = dep_version(App),
    Known = lists:keymember(Crate, 3, Linked ++ Objects),
    case Known orelse precompiled(Module, Opts) of
        {ok, Path, LoadData} ->
            {Path, LoadData};
        {error, Text} ->
            erlang:error('Elixir.RuntimeError':exception(
                           iolist_to_binary(['Elixir.Kernel':inspect(Module), ": ", Text])));
        _ ->
            config(Module, Opts, App, Crate, Linked, Objects, Priv, Version)
    end.

%% Rustler.Compiler:compile_crate/3, for a package that calls it itself:
%% the keys of the config of Rustler that such a package reads. The caller
%% does not give the module of the NIF, so it comes from the metadata file
%% that rustler_precompiled writes just before (nif_module/2).
compile_crate(App, Env, Opts0) ->
    Opts = [{otp_app, App} | proplists:delete(otp_app, Env ++ Opts0)],
    Crate = name(proplists:get_value(crate, Opts, App)),
    Native = case config(nif_module(App, Crate), Opts) of
                 {{_, _, [_PrivDir, N]}, _LoadData} -> N; % :filename.join(PrivDir, N)
                 _ -> ["native/lib", Crate]
             end,
    #{external_resources => [],
      load_from => {App, unicode:characters_to_binary(["priv/", Native])},
      load_data => proplists:get_value(load_data, Opts, 0),
      load_data_fun => proplists:get_value(load_data_fun, Opts, nil)}.

%% The module of the NIF of Crate in App: the newest metadata file of
%% rustler_precompiled for them, else App.
nif_module(App, Crate) ->
    Found = [{filelib:last_modified(File), Module}
             || File <- filelib:wildcard(filename:join(metadata_dir(), "metadata-*.exs")),
                #{otp_app := A, crate := C} <- [read_map(File)],
                A =:= App, name(C) =:= Crate,
                "metadata-" ++ Module <- [filename:basename(File, ".exs")]],
    case lists:sort(Found) of
        [] -> App;
        L -> list_to_atom(element(2, lists:last(L)))
    end.

config(Module, Opts, App, Crate, Linked, Objects, Priv, Version) ->
    case check(Crate, Linked ++ Objects, Version) of
        ok ->
            LoadData = case proplists:get_value(load_data_fun, Opts) of
                           {M, F} when is_atom(M), is_atom(F) -> {{'.', [], [M, F]}, [], []};
                           undefined -> 'Elixir.Macro':escape(
                                          proplists:get_value(load_data, Opts, 0))
                       end,
            Native = unicode:characters_to_list(["native/lib", Crate]),
            Path = case lists:keyfind(Crate, 3, Objects) of
                       false ->
                           unicode:characters_to_list([atom_to_binary(App), "/priv/", Native]);
                       {_, _, _, Vsn} ->
                           copy_objects(App, if Version =:= undefined -> Vsn; true -> Version end,
                                        Priv),
                           %% :filename.join(:code.priv_dir(App), Native), at the load.
                           {{'.', [], [filename, join]}, [],
                            [{{'.', [], [code, priv_dir]}, [], [App]}, Native]}
                   end,
            {Path, LoadData};
        {error, Message} ->
            Text = iolist_to_binary(['Elixir.Kernel':inspect(Module), ": ", Message]),
            case unlinked() of
                stub ->
                    io:format(standard_error,
                              "warning: ~ts. The module compiles with no NIF, and each "
                              "function of the NIF fails at its first call "
                              "(" ?UNLINKED "=stub).~n", [Text]),
                    stub;
                error ->
                    erlang:error('Elixir.RuntimeError':exception(
                                   iolist_to_binary(
                                     [Text, ". To compile the module with no NIF, so that each "
                                      "function of the NIF fails at its first call, set "
                                      ?UNLINKED "=stub"])))
            end
    end.

%% The precompiled NIF of a crate of rustler_precompiled:
%% RustlerPrecompiled.__using__/2 with force_build false, the options of
%% "use Rustler" (Opts), and base_url, version, targets and nif_versions
%% of the metadata file of the module (metadata/1). It gets the file of
%% the current target from base_url, checks it with the checksum file of
%% the package, and extracts it into priv/native of the application.
%% {ok, Path, LoadData} (quoted, Path at the load: code:priv_dir/1),
%% {error, Text}, or none (no metadata: not rustler_precompiled).
precompiled(Module, Opts) ->
    case code:is_loaded('Elixir.RustlerPrecompiled') =/= false
        andalso metadata(Module) of
        #{base_url := _, version := _} = Meta ->
            Keys = [base_url, version, targets, nif_versions],
            Extra = [{K, V} || K <- Keys, #{K := V} <- [Meta], V =/= nil],
            Opts1 = lists:keystore(force_build, 1, Opts ++ Extra, {force_build, false}),
            precompiled_using(Module, Opts1);
        _ ->
            none
    end.

%% The metadata file of rustler_precompiled for Module (its private
%% metadata_file/1): metadata-MODULE.exs in the user cache of
%% rustler_precompiled, or in RUSTLER_PRECOMPILED_GLOBAL_CACHE_PATH.
metadata(Module) ->
    read_map(filename:join(metadata_dir(), "metadata-" ++ atom_to_list(Module) ++ ".exs")).

metadata_dir() ->
    case os:getenv("RUSTLER_PRECOMPILED_GLOBAL_CACHE_PATH") of
        Global when is_list(Global) -> Global;
        false ->
            Os = case os:getenv("MIX_XDG") of
                     false -> #{};
                     _ -> #{os => linux}
                 end,
            filename:basedir(user_cache, "rustler_precompiled/metadata", Os)
    end.

%% A map of Elixir in File (a metadata file or a checksum file of
%% rustler_precompiled), or none.
read_map(File) ->
    case file:read_file(File) of
        {ok, Text} ->
            try 'Elixir.Code':eval_string(Text) of
                {#{} = Map, _} -> Map;
                _ -> none
            catch
                _:_ -> none
            end;
        {error, _} ->
            none
    end.

precompiled_using(Module, Opts1) ->
    case 'Elixir.RustlerPrecompiled':'__using__'(Module, Opts1) of
        {ok, #{load_from := {App, Rel}} = Config} ->
            LoadData = case maps:get(load_data_fun, Config, nil) of
                           {M, F} when is_atom(M), is_atom(F) -> {{'.', [], [M, F]}, [], []};
                           _ -> 'Elixir.Macro':escape(maps:get(load_data, Config, 0))
                       end,
            Native = case unicode:characters_to_list(Rel) of
                         "priv/" ++ R -> R;
                         R -> R
                     end,
            all_platforms() andalso
                try other_builds(Module, App, Native)
                catch
                    Class:Reason ->
                        no_build(App, "the other platforms", 'Elixir.Exception':format(Class, Reason))
                end,
            beam_com_cc:edge() =/= none andalso
                try edge_build(Module, App, Native)
                catch
                    Class1:Reason1 ->
                        no_build(App, "the edge", 'Elixir.Exception':format(Class1, Reason1))
                end,
            %% :filename.join(:code.priv_dir(App), Native), at the load.
            {ok, {{'.', [], [filename, join]}, [],
                  [{{'.', [], [code, priv_dir]}, [], [App]}, Native]}, LoadData};
        {error, Message} ->
            {error, unicode:characters_to_binary(io_lib:format("~ts", [Message]))};
        {force_build, _} ->
            none
    end.

%% A program of -o: the builds of the crate for the other platforms
%% (other_targets/2), as rustler_precompiled gets the build of the
%% current system: the file of the cache of rustler_precompiled, else a
%% download from the URL of the metadata file. The checksum file of the
%% package (in the current directory, the source of the package while
%% it compiles) checks each file. Each build goes into
%% priv/native/beam_com-PLATFORM/ of App, with the name of the NIF of the
%% current system (Native: native/LIB_NAME, the file LIB_NAME.so). A
%% build that the package does not have, or that fails, gives a warning:
%% the program then cannot load the NIF on that platform.
other_builds(Module, App, Native) ->
    #{targets := Targets, target := Target} = metadata(Module),
    {_NifVsn, Triple} = nif_target(Target),
    [case T of
         none ->
             no_build(App, Platform, "the package has no build for it");
         _ ->
             Dir = filename:join(filename:dirname(Native), platform_dir(Platform)),
             build_of(Module, App, Platform, T, Dir, filename:basename(Native) ++ ".so")
     end || {Platform, T} <- other_targets(Targets, target_platform(Triple))],
    ok.

%% The edge part of a program, or --target wasm32 (beam_com_cc:edge/1): the
%% build of the crate for ?EDGE_TARGET, when the package has this target.
%% It goes beside the NIF of the current system, as Native.wasm: the
%% runtime of the edge loads this name (docs/NIFS.md, "At the edge"). A
%% package with no such target gets a warning only for --target wasm32.
edge_build(Module, App, Native) ->
    #{targets := Targets} = metadata(Module),
    case lists:any(fun(T) -> unicode:characters_to_list(T) =:= ?EDGE_TARGET end, Targets) of
        true ->
            build_of(Module, App, "the edge", ?EDGE_TARGET, filename:dirname(Native),
                     filename:basename(Native) ++ ".wasm");
        false ->
            beam_com_cc:edge() =:= wanted
                andalso no_build(App, "the edge", "the package has no build for " ?EDGE_TARGET),
            ok
    end.

%% The NIF version and the target of the key target of the metadata:
%% "nif-2.15-x86_64-unknown-linux-gnu".
nif_target(NifTarget) ->
    "nif-" ++ Rest = unicode:characters_to_list(NifTarget),
    [NifVsn, Triple] = string:split(Rest, "-"),
    {NifVsn, Triple}.

%% The build of the crate for Target, as the file Nif in the folder Dir of
%% the priv directory of App. Platform: its name in a warning.
build_of(Module, App, Platform, Target, Dir, Nif) ->
    Meta = metadata(Module),
    {NifVsn, _} = nif_target(maps:get(target, Meta)),
    Checksums = case read_map("checksum-" ++ atom_to_list(Module) ++ ".exs") of
                    none -> #{};
                    Map -> Map
                end,
    {ok, Nifs} = 'Elixir.RustlerPrecompiled':nifs_from_metadata(Meta),
    Cache = filename:dirname(unicode:characters_to_list(maps:get(cached_tar_gz, Meta))),
    %% Not a variant: LIB_NAME--VARIANT.so.tar.gz.
    Suffix = "-nif-" ++ NifVsn ++ "-" ++ unicode:characters_to_list(Target) ++ ".so.tar.gz",
    case [E || {N, _} = E <- Nifs, lists:suffix(Suffix, unicode:characters_to_list(N))] of
        [{Name, Url} | _] ->
            try other_build(Module, Name, Url, Checksums, Cache,
                            filename:join(code:priv_dir(App), Dir), Nif) of
                ok -> ok;
                {error, Text} -> no_build(App, Platform, Text)
            catch
                Class:Reason ->
                    no_build(App, Platform, 'Elixir.Exception':format(Class, Reason))
            end;
        [] ->
            no_build(App, Platform, ["the package has no build for NIF ", NifVsn])
    end.

%% The archive Name (LIB_NAME.so.tar.gz) extracted into Dir, as
%% rustler_precompiled extracts it into priv/native: the NIF and the
%% libraries that it needs (ex_pdfium has libpdfium.so), with their
%% modes. The NIF LIB_NAME.so then gets the name Nif. ok, or {error, Text}.
other_build(Module, Name, Url, Checksums, Cache, Dir, Nif) ->
    Cached = filename:join(Cache, unicode:characters_to_list(Name)),
    Path = case filelib:is_regular(Cached) of
               true -> Cached;
               false ->
                   case 'Elixir.RustlerPrecompiled':'download_nif_artifacts_with_checksums!'(
                          [{Name, Url}], [{ignore_unavailable, true}]) of
                       [#{path := P}] -> unicode:characters_to_list(P);
                       [] -> none
                   end
           end,
    Lib = filename:join(Dir, filename:rootname(unicode:characters_to_list(Name), ".tar.gz")),
    case Path =/= none andalso
        'Elixir.RustlerPrecompiled':check_integrity_from_map(
          Checksums, unicode:characters_to_binary(Path), Module) of
        false ->
            {error, "the download failed"};
        ok ->
            ok = filelib:ensure_path(Dir),
            case erl_tar:extract(Path, [compressed, {cwd, Dir}]) of
                ok ->
                    case filelib:is_regular(Lib) of
                        true ->
                            case file:rename(Lib, filename:join(Dir, Nif)) of
                                ok -> ok;
                                {error, R} -> {error, file:format_error(R)}
                            end;
                        false -> {error, "the archive has no NIF"}
                    end;
                {error, R} ->
                    {error, erl_tar:format_error(R)}
            end;
        {error, Text} ->
            {error, Text}
    end.

%% The warning for a build of a platform that a program of -o does not
%% have.
no_build(App, Platform, Text) ->
    io:format(standard_error, "~ts: warning: ~p: no precompiled NIF for ~ts: ~ts~n",
              [beam_com:name(), App, Platform, Text]).

%% The native NIF objects of App in beam.com, in the priv directory of App
%% while it compiles (beam_com_build puts them there too). A file that is
%% there stays.
%%
%% Caution: no write goes through a symbolic link. Mix makes the priv
%% directory of a dep in the build path a link to the priv directory of
%% its source (deps/APP/priv), and a write there changes the dep. Such a
%% package gets an error (a RuntimeError of Elixir), and no file changes.
copy_objects(App, Vsn, BeamComPriv) ->
    case code:priv_dir(App) of
        Priv when is_list(Priv) ->
            New = [{F, Data} || {F, Data} <- beam_com_make:nif_files(App, Vsn, BeamComPriv),
                                not filelib:is_regular(filename:join(Priv, F))],
            AppDir = filename:dirname(Priv),
            case lists:any(fun({F, _}) ->
                                   beam_com_make:has_link(AppDir, filename:join("priv", F))
                           end, New) of
                true ->
                    erlang:error('Elixir.RuntimeError':exception(
                                   unicode:characters_to_binary(
                                     beam_com_make:link_text(App, AppDir, Vsn))));
                false ->
                    [begin
                         Path = filename:join(Priv, F),
                         ok = filelib:ensure_dir(Path),
                         ok = file:write_file(Path, Data)
                     end || {F, Data} <- New]
            end,
            ok;
        {error, _} ->
            ok
    end.

%% The switch for a crate that is not linked: stub or error.
unlinked() ->
    case os:getenv(?UNLINKED) of
        "stub" -> stub;
        _ -> error
    end.

%% ok, or {error, Message}. Version: the version of the package that
%% compiles, or undefined.
check(Crate, Linked, Version) ->
    case lists:keyfind(Crate, 3, Linked) of
        {_, _, _, Vsn} when Version =:= undefined; Version =:= Vsn ->
            ok;
        {App, _, _, Vsn} ->
            {error, io_lib:format(
                      "~ts ~ts has a NIF of Rust, and ~ts has the NIF of ~ts ~ts "
                      "(which it always uses). Use ~ts ~ts (in the deps of mix.exs: "
                      "{:~ts, \"~ts\"})",
                      [App, Version, beam_com:name(), App, Vsn, App, Vsn, App, Vsn])};
        false ->
            Names = [[atom_to_list(A), " ", V] || {A, _, _, V} <- Linked],
            {error, io_lib:format(
                      "the Rust crate ~ts is not in ~ts, and ~ts cannot load a NIF "
                      "library. The NIFs of Rust in ~ts: ~ts",
                      [Crate, beam_com:name(), beam_com:name(), beam_com:name(),
                       case Names of [] -> "none"; _ -> lists:join(", ", Names) end])}
    end.

name(A) when is_atom(A) -> atom_to_binary(A);
name(B) when is_binary(B) -> B;
name(L) when is_list(L) -> unicode:characters_to_binary(L).

%% The version of the package App while Mix compiles it, else undefined.
dep_version(App) ->
    case code:is_loaded('Elixir.Mix.Project') of
        {file, _} ->
            try 'Elixir.Mix.Project':config() of
                Config when is_list(Config) ->
                    case {proplists:get_value(app, Config),
                          proplists:get_value(version, Config)} of
                        {App, V} when is_binary(V) -> binary_to_list(V);
                        _ -> undefined
                    end;
                _ -> undefined
            catch
                _:_ -> undefined
            end;
        false ->
            undefined
    end.
