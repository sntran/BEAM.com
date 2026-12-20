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
%%     NetBSD, it also sets the target of Linux for the precompiled NIFs
%%     (linux_target/0).
%%   - Without the package rustler, the module Rustler of beam.com
%%     ('Elixir.Rustler') gives the module of the NIF an on_load function
%%     that loads the linked NIF (using/1 and config/3). This function
%%     calls no module of beam.com: a program or a release of Mix has
%%     none.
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

-export([force_build/1, config/2, using/1, linux_target/0]).

-ifdef(TEST).
-export([linked/1, check/3, unlinked/0, bsd_target/2, metadata/1, precompiled/2]).
-endif.

%% The environment variable of rustler_precompiled that forces the build
%% of each crate with Rustler.
-define(FORCE_BUILD_ALL, "RUSTLER_PRECOMPILED_FORCE_BUILD_ALL").
%% The environment variable of the switch for a crate that is not linked:
%% "stub", or not set (an error).
-define(UNLINKED, "BEAM_COM_UNLINKED_NIFS").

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
     || M <- ['Elixir.Rustler', ?MODULE, beam_com_make, beam_com]],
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

%% On FreeBSD, OpenBSD and NetBSD: set the target of Linux for the
%% precompiled NIFs, in the environment variables TARGET_ARCH, TARGET_OS
%% and TARGET_ABI. rustler_precompiled and the cc_precompiler of
%% elixir_make read them. These packages have no build for such a system,
%% and beam.com loads the shared objects of Linux there (docs/NIFS.md).
%% No change on another system, or when one of the variables has a value.
linux_target() ->
    Values = [os:getenv(V) || V <- ["TARGET_ARCH", "TARGET_OS", "TARGET_ABI"]],
    [os:putenv(Name, Value)
     || {Name, Value} <- bsd_target(erlang:system_info(system_architecture), Values)],
    ok.

%% The variables of linux_target/0 for the system architecture Arch and
%% the values of the three variables: [{Name, Value}].
bsd_target(Arch, [false, false, false]) ->
    case string:split(Arch, "-", all) of
        [Cpu, _Vendor, System | _] ->
            case lists:any(fun(Bsd) -> lists:prefix(Bsd, System) end,
                           ["freebsd", "openbsd", "netbsd"]) of
                true -> [{"TARGET_ARCH", Cpu}, {"TARGET_OS", "linux"}, {"TARGET_ABI", "gnu"}];
                false -> []
            end;
        _ ->
            []
    end;
bsd_target(_Arch, _Values) ->
    [].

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
    Dir = case os:getenv("RUSTLER_PRECOMPILED_GLOBAL_CACHE_PATH") of
              Global when is_list(Global) -> Global;
              false ->
                  Os = case os:getenv("MIX_XDG") of
                           false -> #{};
                           _ -> #{os => linux}
                       end,
                  filename:basedir(user_cache, "rustler_precompiled/metadata", Os)
          end,
    File = filename:join(Dir, "metadata-" ++ atom_to_list(Module) ++ ".exs"),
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
            %% :filename.join(:code.priv_dir(App), Native), at the load.
            {ok, {{'.', [], [filename, join]}, [],
                  [{{'.', [], [code, priv_dir]}, [], [App]}, Native]}, LoadData};
        {error, Message} ->
            {error, unicode:characters_to_binary(io_lib:format("~ts", [Message]))};
        {force_build, _} ->
            none
    end.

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
