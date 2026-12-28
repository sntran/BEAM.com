%% The command line of beam.com. The file starts this module with
%% "-run beam_com main" when its zip has no release:
%%
%%   beam.com [FLAGS] [INPUT] [-- ARGUMENTS]   run INPUT (default: the
%%                                             project in this directory)
%%   beam.com [FLAGS] INPUT -o OUTPUT          make an executable of INPUT
%%   beam.com --help | --version
-module(beam_com).

-export([main/0, name/0, cache_dir/0, vsn/0, otp_version/0]).

-ifdef(TEST).
-export([command/1, build_options/2, help/1, version/0, name/1, run_file/2,
         is_project/1, nif_include/0, fresh/3, write_inputs/2, after_build/3,
         keep/3, self_file/0]).
-endif.

-include_lib("kernel/include/file.hrl").

%% The first element of the term in FILE.inputs (see fresh/3).
-define(INPUTS, beam_com_inputs_1).

main() ->
    Status = try command(init:get_plain_arguments()) of
                 ok -> 0
             catch
                 throw:{error, Format, Args} ->
                     io:format(standard_error, "~ts: " ++ Format ++ "~n",
                               [name() | Args]),
                     1
             end,
    erlang:halt(Status).

command([Help | _]) when Help =:= "--help"; Help =:= "-h" ->
    io:put_chars(help([]));
command(["--version"]) ->
    io:put_chars(version());
command(["--version" | _]) ->
    throw({error, "usage: ~ts --version", [name()]});
command(["--nif-include"]) ->
    io:put_chars([nif_include(), $\n]);
command(["--nif-include" | _]) ->
    throw({error, "usage: ~ts --nif-include", [name()]});
command(["--nif-modules", App, Dir]) ->
    beam_com_wasm:nif_modules(App, Dir);
command(["--nif-modules" | _]) ->
    throw({error, "usage: ~ts --nif-modules APP.com DIR", [name()]});
command([]) ->
    case is_project(".") of
        true -> run(#{input => ".", apps => [], args => []});
        false -> io:put_chars(help([]))
    end;
command(Args) ->
    Opts = build_options(Args, #{apps => []}),
    case Opts of
        #{output := _} -> beam_com_build:run(Opts);
        _ -> run(Opts)
    end.

%% The directory with the headers of a NIF library in WebAssembly
%% (docs/NIFS.md): a copy of priv/include of the wasm application in the
%% cache, for each version of OTP. A file that differs is written again.
nif_include() ->
    Src = case code:priv_dir(wasm) of
              {error, _} -> throw({error, "~ts has no WebAssembly runtime (a build with WASM=0)", [name()]});
              Priv -> filename:join(Priv, "include")
          end,
    Dir = filename:join(cache_dir(), "nif-include-" ++ otp_version()),
    ok = filelib:ensure_path(Dir),
    {ok, Names} = file:list_dir(Src),
    [ok = copy_if_new(filename:join(Src, N), filename:join(Dir, N)) || N <- Names],
    Dir.

copy_if_new(From, To) ->
    {ok, Bin} = file:read_file(From),
    case file:read_file(To) of
        {ok, Bin} -> ok;
        _ -> file:write_file(To, Bin)
    end.

%% A directory with a project of rebar3 or Mix, or an application (src/).
is_project(Dir) ->
    lists:any(fun(F) -> filelib:is_file(filename:join(Dir, F)) end,
              ["mix.exs", "rebar.config", "src"]).

%% Run INPUT: the executable that "-o" would make, in the cache of
%% BEAM.com (made again when the data of a file of INPUT or of this file
%% changes, see fresh/3). This process ends, and beam_com.c replaces it
%% with the executable (execv, at exit; the path in the file
%% BEAM_COM_RUN_FILE), with the arguments after "--": the program gets
%% the terminal, and its exit status is the one of beam.com. The
%% executable keeps the libraries of the NIFs of Linux (nif/), because
%% the program can load a NIF from a file (beam_com_build:nif_libs/2). It
%% has the precompiled NIFs of the current system only.
run(#{target := _}) ->
    throw({error, "--target makes a file for another system: use it with -o", []});
run(#{input := Input} = Opts0) ->
    %% The values of --env and --env-file are in the name of the file: a
    %% change of a .env file makes a new build. With no values, the name
    %% does not change.
    Opts = case beam_com_build:build_env(Opts0) of
               [] -> Opts0;
               Env -> Opts0#{build_env => Env}
           end,
    File = run_file(Input, maps:without([input, args], Opts)),
    Start = os:system_time(second),
    case fresh(File, Input, self_file()) of
        true -> ok;
        {false, Inputs} ->
            ok = filelib:ensure_dir(File),
            beam_com_build:run(Opts#{output => File, quiet => true, nif_libs => true,
                                     nif_platforms => host}),
            keep(File, after_build(Inputs, Input, Start), beam_com_build:missing_nifs())
    end,
    %% beam_com.c runs File at exit (execv): it names the file for its path.
    case os:getenv("BEAM_COM_RUN_FILE") of
        false -> throw({error, "no BEAM_COM_RUN_FILE: run ~ts itself", [File]});
        Run -> ok = filelib:ensure_dir(Run), ok = file:write_file(Run, File)
    end,
    erlang:halt(0).

%% The file of INPUT in the cache: a name from the path of INPUT and the
%% options of the build (the sandbox, the applications).
run_file(Input, Opts) ->
    Abs = filename:absname(Input),
    Hash = binary:encode_hex(crypto:hash(sha256, term_to_binary({Abs, Opts})), lowercase),
    Name = filename:rootname(filename:basename(Abs)),
    filename:join([cache_dir(), "run", Name ++ "-" ++ binary_to_list(binary:part(Hash, 0, 12)) ++ ".com"]).

cache_dir() ->
    Env = fun(V) -> case os:getenv(V) of false -> ""; X -> X end end,
    case {Env("BEAM_COM_CACHE"), Env("XDG_CACHE_HOME"), Env("LOCALAPPDATA"), Env("HOME")} of
        {C, _, _, _} when C =/= "" -> C;
        {_, X, _, _} when X =/= "" -> filename:join(X, "beam.com");
        {_, _, L, _} when L =/= "" -> filename:join(L, "beam.com");
        {_, _, _, H} -> filename:join([H, ".cache", "beam.com"])
    end.

%% The executable File in the cache is fresh when the inputs of its build
%% have the same data: the files of INPUT (not _build, deps, .git and
%% .elixir_ls) and this file (Self). FILE.inputs has an entry for each
%% one, {Key, Meta, Hash, Time}: the names of the file in INPUT, its size
%% and its time of change (Meta), the SHA-256 of its data, and the time
%% of the hash.
%%
%% fresh/3 does not read a file again when its size and its time of
%% change are the same, but only when that time is 2 s or more before the
%% time of its hash. The
%% times of the files have a resolution of 1 s (2 s on FAT), so a change
%% in the same second as the hash can keep the size and the time. The
%% times are POSIX times (UTC): a change of the local time (DST) has no
%% effect.
%%
%% The result is true, or {false, Inputs}: the entries for
%% write_inputs/2 after the build. They come from before the build, so a
%% change during the build makes the next run build again. When File is
%% fresh and fresh/3 read a file again, FILE.inputs gets the new entries.
fresh(File, Input, Self) ->
    Old = read_inputs(File),
    OldMap = case Old of
                 none -> #{};
                 _ -> maps:from_list([{Key, E} || {Key, _, _, _} = E <- Old])
             end,
    Selves = [{[{self, Self}], Self} || Self =/= none],
    {Entries, Read} = lists:unzip(lists:append([inputs(Path, Key, OldMap)
                                                || {Key, Path} <- Selves ++ [{[], Input}]])),
    Inputs = {?INPUTS, lists:keysort(1, Entries)},
    case Old =/= none andalso filelib:is_regular(File)
        andalso hashes(Inputs) =:= hashes({?INPUTS, Old}) of
        true ->
            lists:member(true, Read) andalso write_inputs(File, Inputs),
            true;
        false ->
            {false, Inputs}
    end.

-define(LEFT_OUT, ["_build", "deps", ".git", ".elixir_ls"]).

%% The entries of Path and of the files in it, as {Entry, Read}: Read is
%% true when this function read the data of the file. Key is the list of
%% the names of Path in INPUT.
inputs(Path, Key, Old) ->
    Now = os:system_time(second),
    case file:read_file_info(Path, [{time, posix}]) of
        {ok, #file_info{type = directory}} ->
            case file:list_dir(Path) of
                {ok, Names} ->
                    lists:append([inputs(filename:join(Path, N), Key ++ [N], Old)
                                  || N <- lists:sort(Names), not lists:member(N, ?LEFT_OUT)]);
                {error, Reason} ->
                    [{{Key, directory, {error, Reason}, Now}, false}]
            end;
        {ok, #file_info{type = regular, size = Size, mtime = Time}} ->
            Meta = {Size, Time},
            case Old of
                #{Key := {_, Meta, Hash, HashTime}} when is_integer(HashTime),
                                                         Time + 2 =< HashTime ->
                    [{{Key, Meta, Hash, HashTime}, false}];
                _ ->
                    [{{Key, Meta, file_hash(Path), Now}, true}]
            end;
        {ok, #file_info{type = Type}} ->
            [{{Key, Type, Type, Now}, false}];
        {error, Reason} ->
            [{{Key, error, {error, Reason}, Now}, false}]
    end.

hashes({?INPUTS, Entries}) ->
    [{Key, Hash} || {Key, _, Hash, _} <- Entries].

%% The SHA-256 of the data of a file, read in parts of 1 MiB (this file
%% has tens of MB), or the error of the read.
file_hash(Path) ->
    case file:open(Path, [read, raw, binary]) of
        {ok, F} ->
            try file_hash(F, crypto:hash_init(sha256))
            after file:close(F)
            end;
        {error, Reason} ->
            {error, Reason}
    end.

file_hash(F, State) ->
    case file:read(F, 1 bsl 20) of
        {ok, Data} -> file_hash(F, crypto:hash_update(State, Data));
        eof -> crypto:hash_final(State);
        {error, Reason} -> {error, Reason}
    end.

%% The build of a directory writes rebar.lock or mix.lock when it
%% resolves the versions of the Hex packages (beam_com_hex). The entries
%% of these two files come from after the build, so the next run does not
%% build again for them.
%%
%% The Mix steps of a Mix project (beam_com_mix) also write files in
%% priv/: the assets of assets.deploy, and priv/static/cache_manifest.json
%% of phx.digest, with a new time in it at each build. The entries of the
%% files of priv/ that have a time of change at or after Start (the start
%% of the run) also come from after the build. Thus a change of such a
%% file during the build does not start a new build.
after_build({?INPUTS, Entries}, Input, Start) ->
    Locks = [["rebar.lock"], ["mix.lock"]],
    New = [E || filelib:is_dir(Input), [Name] = Key <- Locks,
                {{_, Meta, _, _} = E, _} <- inputs(filename:join(Input, Name), Key, #{}),
                Meta =/= error],
    Old = maps:from_list([{Key, E} || {Key, _, _, _} = E <- Entries]),
    Mix = filelib:is_dir(Input) andalso filelib:is_regular(filename:join(Input, "mix.exs")),
    Priv = [case {Meta, maps:find(Key, Old)} of
                {{_, Time}, {ok, Before}} when Time < Start -> Before;
                _ -> After
            end || Mix, {{Key, Meta, _, _} = After, _} <- inputs(filename:join(Input, "priv"),
                                                                  ["priv"], Old),
                   Meta =/= error],
    InPriv = fun(Key) -> Mix andalso hd(Key ++ [none]) =:= "priv" end,
    {?INPUTS, lists:keysort(1, New ++ Priv
                            ++ [E || {Key, _, _, _} = E <- Entries,
                                     not lists:member(Key, Locks), not InPriv(Key)])}.

%% The entries of FILE.inputs, or none. Other programs can write the
%% cache, so this function reads the term with the option safe (no new
%% atoms).
read_inputs(File) ->
    try
        {ok, Bin} = file:read_file(inputs_file(File)),
        {?INPUTS, Entries} = binary_to_term(Bin, [safe]),
        _ = length(Entries),
        Entries
    catch
        _:_ -> none
    end.

%% The executable File stays in the cache with its Inputs. With no NIF for
%% the packages Missing, because a download failed, File runs one time:
%% the next run builds again. The FILE.inputs of an older build must go
%% too, because the project can get the data of that build again.
keep(File, Inputs, []) ->
    write_inputs(File, Inputs);
keep(File, _Inputs, Missing) ->
    io:format(standard_error, "~ts: warning: the program has no NIF of ~ts, because the download "
              "failed: the next run tries again~n",
              [name(), lists:join(", ", [atom_to_list(M) || M <- Missing])]),
    _ = file:delete(inputs_file(File)),
    ok.

%% When the write of FILE.inputs fails, the next run builds again.
write_inputs(File, Inputs) ->
    _ = file:write_file(inputs_file(File), term_to_binary(Inputs)),
    ok.

inputs_file(File) ->
    File ++ ".inputs".

%% This file, from the argument -beam_com_exe of beam_com.c.
self_file() ->
    case init:get_argument(beam_com_exe) of
        {ok, [[Exe | _] | _]} -> Exe;
        _ -> none
    end.

%% The name of this file for the messages: beam.com, beam-emu.com, or
%% the name of a copy (also a copy named beam.exe on Windows).
name() ->
    case init:get_argument(beam_com_exe) of
        {ok, [[Exe | _] | _]} -> name(Exe);
        _ -> "beam.com"
    end.

%% The path can have backslashes on Windows, where os:type() is unix.
name(Exe) ->
    filename:rootname(lists:last(string:lexemes(Exe, "/\\"))) ++ ".com".

elixir_version() ->
    case lists:keyfind("elixir", 1, zip_apps()) of
        {_, Vsn} -> Vsn;
        false -> none
    end.

build_options([], #{input := _} = Opts) ->
    Opts;
build_options([], Opts) ->
    case is_project(".") of
        true -> Opts#{input => "."};
        false -> usage()
    end;
build_options(["--" | Args], Opts) ->
    build_options([], Opts#{args => Args});
build_options(["-o", Output | Rest], Opts) ->
    build_options(Rest, Opts#{output => Output});
build_options(["-a", App | Rest], #{apps := Apps} = Opts) ->
    build_options(Rest, Opts#{apps := Apps ++ [list_to_atom(App)]});
build_options([[$-, C] = Flag | Rest], Opts) when C =:= $R; C =:= $W; C =:= $N; C =:= $A ->
    build_options(Rest, Opts#{allow => beam_com_build:allow(Flag, maps:get(allow, Opts, #{}))});
build_options(["--allow-" ++ _ = Flag | Rest], Opts) ->
    build_options(Rest, Opts#{allow => beam_com_build:allow(Flag, maps:get(allow, Opts, #{}))});
build_options(["--deny-" ++ _ = Flag | _], _Opts) ->
    beam_com_build:allow(Flag, #{});
build_options(["--main", Module | Rest], Opts) ->
    build_options(Rest, Opts#{main => list_to_atom(Module)});
build_options(["--tool", Tool | Rest], Opts) when Tool =:= "rebar"; Tool =:= "mix" ->
    build_options(Rest, Opts#{tool => list_to_atom(Tool)});
build_options(["--tool", "mix-release" | Rest], Opts) ->
    build_options(Rest, Opts#{tool => mix_release});
build_options(["--tool", Tool | _], _Opts) ->
    throw({error, "--tool is rebar, mix or mix-release, not ~ts", [Tool]});
build_options(["--extract-priv", App | Rest], Opts) ->
    build_options(Rest, Opts#{extract_priv => maps:get(extract_priv, Opts, []) ++ [list_to_atom(App)]});
build_options(["--no-edge" | Rest], Opts) ->
    build_options(Rest, Opts#{edge => false});
%% --page wrote a site with a native app.com (before 0.1.0). The site of
%% --target wasm32 (DIR/page) needs no native program, and no host with
%% range requests.
build_options(["--page" | _], _Opts) ->
    throw({error, "there is no option --page: use \"~ts INPUT -o DIR --target wasm32\", "
           "and publish DIR/page", [name()]});
build_options(["--cacerts", File | Rest], Opts) ->
    build_options(Rest, Opts#{cacerts => File});
%% --env NAME=VALUE and --env-file[=FILE], as Deno: see
%% beam_com_build:build_env/1. --env-file with no file is .env.
build_options(["--env", Var | Rest], Opts) ->
    build_options(Rest, add_env(Var, Opts));
build_options(["--env=" ++ Var | Rest], Opts) ->
    build_options(Rest, add_env(Var, Opts));
build_options(["--env-file" | Rest], Opts) ->
    build_options(Rest, Opts#{env_files => maps:get(env_files, Opts, []) ++ [default]});
build_options(["--env-file=" | _], _Opts) ->
    throw({error, "--env-file= needs a file", []});
build_options(["--env-file=" ++ File | Rest], Opts) ->
    build_options(Rest, Opts#{env_files => maps:get(env_files, Opts, []) ++ [File]});
build_options(["--target", Target | Rest], Opts) ->
    build_options(Rest, Opts#{target => beam_com_build:check_target(Target)});
build_options([Option], _Opts) when Option =:= "-o"; Option =:= "-a";
                                    Option =:= "--target"; Option =:= "--main";
                                    Option =:= "--tool"; Option =:= "--extract-priv";
                                    Option =:= "--cacerts"; Option =:= "--env" ->
    throw({error, "option ~ts needs a value", [Option]});
build_options([[$- | _] = Option | _], _Opts) ->
    throw({error, "unknown option ~ts", [Option]});
build_options([Input | Rest], Opts) when not is_map_key(input, Opts) ->
    old_command(Input),
    build_options(Rest, Opts#{input => Input});
build_options([Arg | _], #{input := Input}) ->
    %% "beam.com build app.erl" with a directory build: still the old command.
    is_old_command(Input) andalso old_hint(Input),
    throw({error, "~ts: the arguments of the program come after \"--\" (see ~ts --help)",
           [Arg, name()]}).

%% The commands before beam.com 0.2 (help, version and build): a hint,
%% when there is no file of that name.
%% A variable of --env: NAME=VALUE, with a NAME (an empty VALUE is a
%% value). beam_com_build:build_env/1 checks the name.
add_env(Var, Opts) ->
    case string:split(Var, "=") of
        [Name, Value] when Name =/= "" ->
            Opts#{env => maps:get(env, Opts, []) ++ [{Name, Value}]};
        _ ->
            throw({error, "--env ~ts: not NAME=VALUE", [Var]})
    end.

old_command(Input) ->
    case is_old_command(Input) andalso not filelib:is_file(Input) of
        true -> old_hint(Input);
        false -> ok
    end.

is_old_command(Input) -> lists:member(Input, ["build", "help", "version"]).

old_hint(Input) ->
    New = #{"build" => "~ts INPUT -o OUTPUT", "help" => "~ts --help",
            "version" => "~ts --version"},
    throw({error, "there is no command ~ts: use \"" ++ maps:get(Input, New) ++ "\"",
           [Input, name()]}).

usage() ->
    throw({error, "usage: " ++ usage_text() ++ "(see ~ts --help)", [name()]}).

usage_text() ->
    Name = name(),
    Name ++ " [FLAGS] [INPUT] [-- ARGUMENTS]    run INPUT~n"
    "       " ++ Name ++ " [FLAGS] INPUT -o OUTPUT        make an executable~n".

%% The text of "beam.com --help".
help([]) ->
    Name = name(),
    Pad = lists:duplicate(length(Name) + 1, $\s),
    {Runtime, Inputs, Tools} =
        case elixir_version() of
            none -> {[], "a .erl file with main/1, an application directory\n"
                         "            (rebar3), or a release directory (_build/prod/rel/NAME)\n", []};
            Elixir -> {[" and Elixir ", Elixir],
                       "a .erl, .ex or .exs file with main/1, an application\n"
                       "            directory (rebar3 or Mix), or a release directory\n"
                       "            (_build/prod/rel/NAME)\n",
                       ["  mix, iex, elixir, elixirc [ARGUMENTS]\n"
                        "            the tools of Elixir, as with an Elixir installation\n"
                        "            (\"", Name, " mix test\")\n"]}
        end,
    ["BEAM.com: Erlang/OTP ", otp_version(), Runtime, " in one executable file, for\n"
     "Linux, macOS, Windows and the BSDs, on x86_64 and aarch64.\n"
     "\n"
     "usage: ", Name, " [FLAGS] [INPUT] [-- ARGUMENTS]\n",
     Pad, "run INPUT (default: the project in this directory)\n"
     "       ", Name, " [FLAGS] INPUT -o OUTPUT\n",
     Pad, "make an executable of INPUT\n"
     "       ", Name, " --help | --version | --nif-include | --nif-modules APP.com DIR\n"
     "\n"
     "  INPUT     ", Inputs,
     "  ARGUMENTS the arguments of the program\n"
     "  -o OUTPUT make the executable OUTPUT (with the compiled code, an OTP\n"
     "            release with the applications that the code needs, and the\n"
     "            runtime of ", Name, "), and do not run it\n"
     "  -a APP    an OTP application to add (for calls that the builder\n"
     "            cannot see, such as apply/3)\n"
     "  --allow-read[=PATH,...]  --allow-write[=PATH,...]  --allow-net[=HOST,...]\n"
     "  --allow-run[=PROGRAM,...]  --allow-all\n"
     "            the sandbox, as the permissions of Deno (Linux, OpenBSD,\n"
     "            macOS arm64 and Windows): with one of them, the program can\n"
     "            do only what they allow. -R, -W, -N and -A are short for\n"
     "            --allow-read, --allow-write, --allow-net and --allow-all.\n"
     "            PATH: a file or directory that the program can read (and\n"
     "            write); without paths, all.\n"
     "            PROGRAM: a program that it can run (a port), by path or by\n"
     "            name; without programs, all. HOST: a name, *.DOMAIN, or an\n"
     "            IP address (IPv6 in brackets), with an optional :PORT; without\n"
     "            hosts, all. Reading or writing another file, or a socket of\n"
     "            another host, gives {error, eacces}, and a socket or a port\n"
     "            without the flag {error, eperm}. BEAM_COM_ALLOW\n"
     "            (\"read=/etc;net\") gives permissions to a program that has\n"
     "            none in its file. The host list also works on macOS, Windows\n"
     "            and the BSDs.\n"
     "  --target TARGET\n"
     "            (with -o) a native file for one system, not an APE file:\n"
     "            x86_64-unknown-linux-gnu, aarch64-unknown-linux-gnu,\n"
     "            x86_64-unknown-freebsd or x86_64-apple-darwin (also\n"
     "            x86_64-linux, aarch64-linux, x86_64-freebsd, x86_64-macos).\n"
     "            wasm32 with -o FILE.com: only the part that the WebAssembly\n"
     "            runtime reads (a zip with the release and the edge part), with\n"
     "            no native program: about 25 MB less, for serve(app) of the\n"
     "            npm package beam.com. It does not run natively.\n"
     "            wasm32 with -o DIR: the files of a Worker, and DIR/page, a\n"
     "            static site that runs the app in the browser of each\n"
     "            visitor (GitHub Pages)\n"
     "  --no-edge (with -o) no WebAssembly part in OUTPUT. By default, the\n"
     "            same file also runs in the WebAssembly runtime (Workers,\n"
     "            Deno, a web page), with about 40 to 80 KB more\n"
     "  --cacerts FILE\n"
     "            the trusted root certificates of the WebAssembly runtime\n"
     "            (TLS), a PEM file, in the edge part of OUTPUT; by default,\n"
     "            none\n"
     "  --env NAME=VALUE  --env-file[=FILE]\n"
     "            a variable of the program, or the variables of a\n"
     "            file of NAME=VALUE lines (.env by default), as Deno. The\n"
     "            program gets each one that its environment does not have:\n"
     "            natively, on Workers, on Deno and in a web page. A later\n"
     "            file wins, and --env wins over the files. Do not give a\n"
     "            secret: the new file holds the values\n"
     "  --main MODULE\n"
     "            for an application: the module whose main/1 runs, with the\n"
     "            arguments, after the start (as an escript); found in\n"
     "            rebar.config (escript) or mix.exs (:escript) when not given\n"
     "  --extract-priv APP\n"
     "            an application whose priv files are copied to real files at\n"
     "            the first start (for other programs that read them);\n"
     "            automatic for a project (not a release) when priv has an\n"
     "            executable file\n"
     "  --tool rebar|mix|mix-release\n"
     "            the layout of a directory with both rebar.config and mix.exs\n"
     "            (default: rebar); mix-release: Mix gets the deps and makes\n"
     "            the release (the default for a Mix project with\n"
     "            config/runtime.exs, git deps, compilers or assets.deploy)\n"
     "\n"
     "A run builds the executable in the cache of ", Name, " (BEAM_COM_CACHE, else\n"
     "~/.cache/beam.com), again when the data of a file of INPUT changes, and\n"
     "runs it.\n"
     "\n"
     "The tools:\n"
     "  escript FILE [ARGUMENTS]\n"
     "            run an escript\n"
     "  --nif-include\n"
     "            write the headers of a NIF library in WebAssembly (erl_nif.h\n"
     "            for wasm32-wasip1) to the cache, and print their directory.\n"
     "            load_nif/2 loads PATH.wasm when there is no native library\n"
     "  --nif-modules APP.com DIR\n"
     "            write DIR/nifs.js and DIR/nifs/ with the NIF libraries in\n"
     "            WebAssembly of APP.com, for a Worker that runs it:\n"
     "            serve(app, { nifs }) of the npm package beam.com\n",
     Tools,
     "  -FLAG ...  the flags of erl (\"-sname me -remsh app\"): run as erl\n"
     "  epmd [ARGUMENTS]\n"
     "            epmd, which -sname, -name and -remsh start\n"
     "  inotifywait, mac_listener\n"
     "            the file watcher of the file_system package\n"
     "\n"
     "A copy of this file or a link to it with the name of a tool (escript",
     case Tools of [] -> ""; _ -> ",\nmix, iex, elixir, elixirc; also mix.com, iex.com, ..." end,
     ") runs that tool.\n"
     "To run an OTP release, add it to the zip of a copy of ", Name, ".\n"
     "More: https://github.com/sntran/BEAM.com\n"].

%% The text of "beam.com version".
version() ->
    _ = application:load(beam_com),
    {Family, Name} = os:type(),
    Apps = lists:sort([{atom_to_list(A), V}
                       || {A, _, V} <- application:loaded_applications()] ++
                      zip_apps()),
    [name(), " ", vsn(), "\n",
     commit_line(),
     io_lib:format("  Erlang/OTP  : ~ts~n", [otp_version()]),
     case elixir_version() of
         none -> [];
         Elixir -> io_lib:format("  Elixir      : ~ts~n", [Elixir])
     end,
     io_lib:format("  ERTS        : ~ts~n", [erlang:system_info(version)]),
     io_lib:format("  Emulator    : ~ts~n", [erlang:system_info(emu_flavor)]),
     io_lib:format("  OS type     : ~p/~p~n", [Family, Name]),
     io_lib:format("  Architecture: ~ts~n", [erlang:system_info(system_architecture)]),
     io_lib:format("  Schedulers  : ~p~n", [erlang:system_info(schedulers)]),
     %% The Elixir packages whose NIFs are linked (see beam_com_make).
     case application:get_env(beam_com, nifs, []) of
         [] -> [];
         Nifs -> io_lib:format("  Linked NIFs : ~ts~n",
                               [lists:join(" ", [[atom_to_list(A), "-", V]
                                                 || {A, V} <- Nifs])])
     end,
     %% The packages with NIF files in the zip (priv/nifs of beam_com): a
     %% NIF library in WebAssembly, or native NIF objects. A source that is
     %% not the Hex package of the name follows the name.
     case beam_com_make:nif_dirs(beam_com_make:priv()) of
         [] -> [];
         Dirs -> io_lib:format("  NIF files   : ~ts~n",
                               [lists:join(" ", [[atom_to_list(A), "-", V,
                                                  case S of
                                                      hex -> "";
                                                      _ -> [" (", beam_com_make:source_text(S), ")"]
                                                  end]
                                                 || {A, V, S} <- Dirs])])
     end,
     io_lib:format("  Applications: ~ts~n",
                   [lists:join(" ", [[A, "-", V] || {A, V} <- lists:usort(Apps)])])].

%% The line of the commit of the source of the build, and of its date,
%% from the .app file (BEAM_COM_COMMIT of scripts/steps.sh). A build in a
%% tree with no git has no commit, and no line.
commit_line() ->
    _ = application:load(beam_com),
    case {application:get_env(beam_com, commit), application:get_env(beam_com, commit_date)} of
        {{ok, Commit}, {ok, Date}} when Commit =/= "", Date =/= "" ->
            io_lib:format("  Commit      : ~ts (~ts)~n", [Commit, Date]);
        {{ok, Commit}, _} when Commit =/= "" ->
            io_lib:format("  Commit      : ~ts~n", [Commit]);
        _ ->
            []
    end.

vsn() ->
    _ = application:load(beam_com),
    case application:get_key(beam_com, vsn) of
        {ok, Vsn} -> Vsn;
        undefined -> "(unknown version)"
    end.

%% The full OTP version (29.2.1), which the build (scripts/steps.sh)
%% writes into the .app
%% file. erlang:system_info(otp_release) gives only the major version.
otp_version() ->
    _ = application:load(beam_com),
    case application:get_env(beam_com, otp_version) of
        {ok, Vsn} when Vsn =/= "" -> Vsn;
        _ -> erlang:system_info(otp_release)
    end.

%% The applications in the lib directory ("NAME-VSN"), also the ones that
%% are not loaded, as {"NAME", "VSN"}. The version starts at
%% the first "-" before a digit (beam_com_build:split_dir/1): thus
%% "elixir-1.21.0-rc.0" is Elixir 1.21.0-rc.0, not "elixir-1.21.0".
zip_apps() ->
    Lib = code:lib_dir(),
    [{atom_to_list(Name), Vsn}
     || D <- filelib:wildcard("*-*", Lib),
        filelib:is_dir(filename:join(Lib, D)),
        {Name, Vsn} <- [beam_com_build:split_dir(D)], Vsn =/= none].
