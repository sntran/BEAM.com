%% The C code of a NIF, compiled by beam.com itself (docs/NIFS.md, "C code
%% of a project"). The compiler is TinyCC (scripts/tcc.sh): the zip of
%% beam.com has one program for each CPU, with the headers of C and of
%% erl_nif.h, so the computer needs no compiler.
%%
%% The code of a library NAME gives NAME.x86_64.so and NAME.aarch64.so,
%% shared objects of Linux. The loader of beam.com runs them on each system
%% (c_src/cosmo/beam_com_nif_so.c), and takes the one of its CPU. A
%% program of -o has both. The run of a project has only the one of the
%% computer.
%%
%% The edge part of a program, and --target wasm32, get NAME.wasm too, a
%% library in WebAssembly of a second compiler, wcc of xcc (scripts/xcc.sh).
%% "wasm32" is then one more CPU here (edge/1).
%%
%% The code of a project or a package is (plan/1):
%%
%%   1. port_specs of rebar.config, the option of the rebar3 plugin pc:
%%      the files and the name of each library. port_env gives the flags.
%%      rebar.config.script can change these terms, as in rebar3.
%%   2. A hook of rebar.config that runs make, or elixir_make: the make in
%%      the zip runs the Makefile (beam_com_cc_make).
%%   3. With no port_specs and no build file (?BUILD_FILES): each file
%%      c_src/NAME.c with ERL_NIF_INIT is the library priv/NAME, with the
%%      other files of c_src/*.c. NAME.cc, .cpp and .cxx too.
%%
%% TinyCC compiles C. C++ code, and C code that needs a type or a function
%% that TinyCC does not have (needs_clang/1), get clang, which beam_com_cxx
%% downloads one time, and TinyCC links its objects. Code that needs a library of the
%% computer, and C++ code at the edge, gives a warning for a package, and an
%% error for the project (a warning when its priv directory has the library
%% of another build). BEAM_COM_CC=0 turns this module off, and
%% BEAM_COM_CC=clang gives the C code to clang too, because its code is
%% faster.
-module(beam_com_cc).

-export([nifs/3, plan/1, plan/2, can_build/1, write/4, make/3, make/4, make_hook/1, edge/0, edge/1, file/2,
         note/1, is_long/1, needs_clang/1]).

-ifdef(TEST).
-export([flags/2, flags/3, words/1, inputs/2, fresh/2, rebar_config/1]).
-endif.

-include_lib("kernel/include/file.hrl").

%% A project with one of these files says itself how to compile its code.
-define(BUILD_FILES, ["[Mm]akefile*", "GNUmakefile", "*.mk", "CMakeLists.txt", "configure", "*.sh",
                      "build.zig", "meson.build", "binding.gyp"]).
%% The system that the libraries are for, in the form of the regular
%% expressions of port_specs and port_env.
-define(SYSTEM(Arch), Arch ++ "-unknown-linux-gnu-64-unix").
-define(ARCHS, ["x86_64", "aarch64"]).
-define(EDGE, "wasm32").
-define(TIMEOUT, 600000).
-define(CXX, [".cc", ".cpp", ".cxx", ".C"]).

%% The libraries of the C code of the application Name in Dir, for its priv
%% directory: [{File, Data}]. Options: dep (true: a problem is a warning),
%% config (the terms of rebar.config, when the caller has them), and make
%% (the build of elixir_make, see beam_com_cc_make:build/3).
nifs(Name, Dir, Options) ->
    Dep = maps:get(dep, Options, false),
    Archs = archs(Name),
    case Archs =/= [] andalso plan_of(Dir, Options) of
        false ->
            [];
        {error, Why} ->
            problem(Dep, Name, any(Archs), Why),
            [];
        none ->
            [];
        Plan ->
            Tmp = beam_com_build:temp_dir("cc"),
            try libraries(Name, Dir, Plan, Archs, Tmp, Dep)
            after file:del_dir_r(Tmp)
            end
    end.

libraries(Name, Dir, {ok, Libs}, Archs, Tmp, Dep) ->
    Priv = filename:join(Dir, "priv"),
    lists:append([begin
                      {Files, Errors} = library(Name, Dir, L, for(Archs, Priv, Lib), Tmp, Dep),
                      problems(Dep, Name, Priv, Lib, Errors),
                      Files
                  end || #{name := Lib} = L <- Libs]);
libraries(Name, Dir, {make, What}, Archs, Tmp, Dep) ->
    Priv = filename:join(Dir, "priv"),
    {Files, Errors} = make_files(Name, What#{root => Dir}, for(Archs, Priv, "**/*"),
                                 fun(Arch) -> filename:join(Tmp, Arch) end),
    problems(Dep, Name, Priv, "*", Errors),
    Files.

%% {[{File, Data}], [{Arch, Text}]}: one library, for each CPU.
library(Name, Dir, #{name := Lib} = L, Archs, Tmp, Dep) ->
    Results = [begin
                   Path = filename:join(Tmp, file(Lib, Arch)),
                   ok = filelib:ensure_dir(Path),
                   {Arch, Path, compile(Name, Dir, L, Arch, Path, Dep)}
               end || Arch <- Archs],
    {[{file(Lib, Arch), Data} || {Arch, Path, ok} <- Results, {ok, Data} <- [file:read_file(Path)]],
     [{Arch, Why} || {Arch, _, {error, Why}} <- Results]}.

%% The file of the library Lib in priv for a CPU.
file(Lib, ?EDGE) -> Lib ++ ".wasm";
file(Lib, Arch) -> Lib ++ "." ++ Arch ++ ".so".

%% The CPUs of a library, but not the edge when Priv has its own file.
for(Archs, Priv, Lib) ->
    [Arch || Arch <- Archs, Arch =/= ?EDGE orelse filelib:wildcard(Lib ++ ".wasm", Priv) =:= []].

%% The same for the tools of Elixir: the libraries go into Priv, the priv
%% directory of the application in the build path. A library that is newer
%% than its files stays. ok, or error: a library is not there, and a
%% warning told it.
%%
%% The option again (true): Mix compiled the application before, and calls
%% this after each compile of the project. Then it makes only what no
%% earlier call tried, so an error gives one warning: for example the
%% library of the other CPU, when a program of -o comes after a run.
write(Name, Dir, Priv, Options) ->
    Dep = maps:get(dep, Options, false),
    Again = maps:get(again, Options, false),
    Archs = archs(Name),
    case Archs =/= [] andalso plan_of(Dir, Options) of
        false ->
            ok;
        {ok, Libs} ->
            Failed = fun(Arch) -> filename:join(tree(Priv, Name, Arch), "failed") end,
            Results = [{Lib, Arch, compile(Name, Dir, L, Arch, Path, Dep)}
                       || #{name := Lib} = L <- Libs, Arch <- for(Archs, filename:join(Dir, "priv"), Lib),
                          Path <- [filename:join(Priv, file(Lib, Arch))],
                          Inputs <- [inputs(Dir, L)],
                          not fresh(Path, Inputs),
                          not (Again andalso fresh(Failed(Arch), Inputs) andalso tried(Failed(Arch))),
                          ok =:= filelib:ensure_dir(Path)],
            [case Result of
                 ok -> file:delete(Failed(Arch));
                 {error, _} -> failed(Failed(Arch))
             end || {_, Arch, Result} <- Results],
            Status = [problems(Dep, Name, Priv, Lib, [{Arch, Why} || {L, Arch, {error, Why}} <- Results,
                                                                     L =:= Lib])
                      || #{name := Lib} <- Libs],
            compiled(Name, [file(Lib, Arch) || {Lib, Arch, ok} <- Results]),
            case lists:member(error, Status) of true -> error; false -> ok end;
        {make, What} ->
            write_make(Name, What#{root => Dir}, Priv, Archs, Dep, Again);
        {error, Why} ->
            Again orelse problem(Dep, Name, any(Archs), Why),
            error;
        none when Again ->
            %% elixir_make made the libraries (make/4).
            case file:read_file(recipe(Priv, Name)) of
                {ok, Bin} -> write_make(Name, binary_to_term(Bin, [safe]), Priv, Archs, Dep, Again);
                {error, _} -> ok
            end;
        none ->
            ok
    end.

write_make(Name, What, Priv, Archs0, Dep, Again) ->
    Failed = fun(Arch) -> filename:join(tree(Priv, Name, Arch), "failed") end,
    Archs = [Arch || Arch <- Archs0, not (Again andalso filelib:is_dir(tree(Priv, Name, Arch))
                                              andalso tried(Failed(Arch)))],
    {_, Errors} = make_write(Name, What, Priv, Archs),
    [failed(Failed(Arch)) || {Arch, _} <- Errors],
    problems(Dep, Name, Priv, "*", Errors).

%% The file of a build that failed. With no clang, because a download
%% failed, the next beam.com tries again: then the file has the number of
%% this process.
failed(File) ->
    ok = filelib:ensure_dir(File),
    ok = file:write_file(File, case beam_com_cxx:failed() of
                                   true -> os:getpid();
                                   false -> ""
                               end).

%% No beam.com needs to try the build again that wrote File (failed/1).
tried(File) ->
    case file:read_file(File) of
        {ok, <<_, _/binary>> = Pid} -> binary_to_list(Pid) =:= os:getpid();
        _ -> true
    end.

compiled(_Name, []) -> ok;
compiled(Name, Outs) ->
    io:format("beam.com: compiled the C code of ~ts: ~ts~n", [Name, lists:join(", ", Outs)]).

plan_of(_Dir, #{make := What}) -> {make, What};
plan_of(Dir, #{config := Config}) -> plan(Dir, Config);
plan_of(Dir, _Options) -> plan(Dir).

%% --- a Makefile ----------------------------------------------------------------

%% elixir_make in the tools of Elixir: beam_com_make calls this for the
%% package App, with the directory and the arguments of make, and
%% MIX_APP_PATH. The variables of elixir_make are in the environment.
%% {error, Text} when there is no library for this computer.
make(App, Cwd, Args, AppPath) ->
    Priv = filename:join(AppPath, "priv"),
    case {os:getenv("BEAM_COM_CC"), lists:member("clean", Args)} of
        {_, true} ->
            [file:del_dir_r(tree(Priv, App, Arch)) || Arch <- [?EDGE | ?ARCHS]],
            _ = file:delete(recipe(Priv, App)),
            ok;
        {"0", _} ->
            {error, "no compiler"};
        _ ->
            Root = root(Cwd),
            Env = [V || {_, Value} = V <- os:env(),
                        string:find(Value, Root) =/= nomatch
                            orelse string:find(Value, AppPath) =/= nomatch],
            What = #{root => Root, cwd => Cwd, args => Args, env => Env, app_path => AppPath},
            case make(App, What, Priv) of
                none -> {error, "no compiler"};
                Result -> Result
            end
    end.

%% The same for the build What of beam_com_cc_make:build/3, into Priv.
%% none: it worked and made no library.
make(App, What, Priv) ->
    ok = filelib:ensure_dir(recipe(Priv, App)),
    ok = file:write_file(recipe(Priv, App), term_to_binary(What)),
    {Files, Errors} = make_write(App, What, Priv, lists:uniq(archs() ++ archs(App))),
    case lists:keyfind(host(), 1, Errors) of
        {_, Why} ->
            {error, Why};
        false when Files =:= [], Errors =:= [] ->
            none;
        false ->
            _ = problems(true, App, Priv, "*", Errors),
            ok
    end.

%% The directory of the package: the first one from Dir up with mix.exs.
root(Dir) ->
    case filelib:is_regular(filename:join(Dir, "mix.exs")) of
        true -> Dir;
        false ->
            case filename:dirname(Dir) of
                Dir -> Dir;
                Up -> root(Up)
            end
    end.

%% The copy of the package for make, in the build path of Priv
%% (_build/ENV/lib/APP/priv). It stays there, so make runs again only
%% after a change.
tree(Priv, Name, Arch) ->
    Build = filename:dirname(filename:dirname(filename:dirname(filename:absname(Priv)))),
    filename:join([Build, "beam_com_cc", Arch, Name]).

%% The file with the last arguments and variables of elixir_make, for
%% write/4 with the option again.
recipe(Priv, Name) -> tree(Priv, atom_to_list(Name) ++ ".recipe", "make").

%% The result of make_files/4.
make_write(Name, #{root := Root} = What, Priv, Archs) ->
    {Files, Errors} = make_files(Name, What, for(Archs, filename:join(Root, "priv"), "**/*"),
                                 fun(Arch) -> tree(Priv, Name, Arch) end),
    compiled(Name, [File || {File, Data} <- Files,
                            Path <- [filename:join(Priv, File)],
                            file:read_file(Path) =/= {ok, Data},
                            ok =:= filelib:ensure_dir(Path),
                            ok =:= file:write_file(Path, Data)]),
    {Files, Errors}.

%% {[{File, Data}], [{Arch, Text}]}: the libraries and the errors. The
%% makes of the two CPUs run at the same time.
make_files(Name, What0, Archs, Tree) ->
    What = What0#{name => atom_to_list(Name)},
    Runs = [{Arch, spawn_monitor(fun() ->
                                         exit({made, beam_com_cc_make:build(What, Arch, Tree(Arch))})
                                 end)} || Arch <- Archs],
    Results = [receive
                   {'DOWN', Ref, process, _, {made, Result}} -> {Arch, Result};
                   {'DOWN', Ref, process, _, Reason} -> {Arch, {error, io_lib:format("~tP", [Reason, 20])}}
               end || {Arch, {_Pid, Ref}} <- Runs],
    [io:format(standard_error, "~ts: warning: the Makefile of ~ts for ~ts: ~ts~n",
               [beam_com_make:name(), Name, Arch, Note])
     || {Arch, {ok, _, Note}} <- Results, Note =/= none],
    {[{file(Lib, Arch), Data} || {Arch, {ok, Libs, _}} <- Results, {Lib, Data} <- Libs],
     [{Arch, Why} || {Arch, {error, Why}} <- Results]}.

%% The make of a hook of rebar.config ({pre_hooks, [{"linux", compile,
%% "make -C c_src"}]}), or none.
hook(Config) ->
    Hooks = [Args || {Key, Hooks} <- Config, Key =:= pre_hooks orelse Key =:= post_hooks,
                     is_list(Hooks), Hook <- Hooks, {compile, Args} <- [make_hook(Hook)]],
    case Hooks of
        [Args | _] -> {make, #{args => Args}};
        [] -> none
    end.

%% {Provider, Args} for a hook that only runs make, else none.
make_hook({Regex, Provider, Command}) ->
    case matches(Regex, "x86_64") of
        true -> make_hook({Provider, Command});
        false -> none
    end;
make_hook({Provider, Command}) when is_atom(Provider), is_list(Command) ->
    case {re:run(Command, "[;|&<>`$()]", [{capture, none}]), words(Command)} of
        {nomatch, [Make | Args]} when Make =:= "make"; Make =:= "gmake" -> {Provider, Args};
        _ -> none
    end;
make_hook(_) ->
    none.

%% Priv has the library Lib of another build: a compiler of the computer,
%% or a file of the project.
built(Priv, Lib) -> filelib:wildcard(Lib ++ ".{so,dll,wasm,x86_64.o,aarch64.o}", Priv) =/= [].

%% beam.com has the NIF of the package: ERTS finds it before a file.
linked(Name) -> lists:member(Name, beam_com_mix:linked()).

%% The problems of one library, or of one make: [{Arch, Text}]. ok or
%% error. The edge gets no line of its own when a CPU has a problem too: it
%% is the same one (C++ code, a header that is not there). The edge part of
%% a program of -o is not all of the program, so its problem is always a
%% warning, and the result is ok.
problems(_Dep, _Name, _Priv, _Lib, []) ->
    ok;
problems(Dep, Name, Priv, Lib, Errors) ->
    case lists:keytake(?EDGE, 1, Errors) of
        {value, {_, Why}, []} ->
            problem(Dep orelse edge() =:= optional orelse built(Priv, Lib), Name, ?EDGE, Why),
            case edge() of optional -> ok; _ -> error end;
        Native ->
            Rest = case Native of {value, _, Es} -> Es; false -> Errors end,
            [problem(Dep orelse built(Priv, Lib), Name, Arch, Why) || {Arch, Why} <- Rest],
            error
    end.

problem(true, Name, Arch, Why) ->
    {For, Where} = case Arch of
                       any -> {"", ""};
                       ?EDGE -> {" for WebAssembly", " at the edge"};
                       _ -> {" for " ++ Arch, " on that CPU"}
                   end,
    io:format(standard_error, "~ts: warning: the C code of ~ts is not compiled~ts, so its NIF "
              "does not load~ts: ~ts~n", [beam_com_make:name(), Name, For, Where, Why]),
    Arch =/= ?EDGE andalso beam_com_cxx:failed() andalso beam_com_build:missing_nif(Name);
problem(false, _Name, any, Why) ->
    throw({error, "the C code: ~ts", [Why]});
problem(false, _Name, ?EDGE, Why) ->
    throw({error, "the C code, for WebAssembly: ~ts", [Why]});
problem(false, _Name, Arch, Why) ->
    throw({error, "the C code, for ~ts: ~ts", [Arch, Why]}).

%% The CPU of a problem that all of Archs have.
any([?EDGE]) -> ?EDGE;
any(_) -> any.

%% The CPUs of a build of the application Name. beam.com has the NIF of
%% some packages, and its runtime for the edge has the NIF of some.
archs(Name) ->
    [Arch || not linked(Name), Arch <- archs()]
        ++ [?EDGE || edge() =/= none, not lists:member(Name, beam_com_wasm:edge_nifs()),
                     compiler(?EDGE) =/= false].

%% Both for a program of -o, else the CPU of the computer (beam_com_rustler:
%% platforms/1).
archs() ->
    case beam_com_rustler:all_platforms() orelse os:getenv("BEAM_COM_NIF_PLATFORMS") =:= "all" of
        true -> ?ARCHS;
        false -> [host()]
    end.

%% The libraries in WebAssembly of a build: none (the run of a project),
%% optional (the edge part of a program of -o), or wanted (--target wasm32).
%% The tools of Elixir run in another process, which has the variable.
edge(Which) when Which =:= none; Which =:= optional; Which =:= wanted ->
    persistent_term:put({?MODULE, edge}, Which).

edge() ->
    case {persistent_term:get({?MODULE, edge}, none), os:getenv("BEAM_COM_NIF_EDGE")} of
        {none, "optional"} -> optional;
        {none, "wanted"} -> wanted;
        {Which, _} -> Which
    end.

host() -> hd(string:split(erlang:system_info(system_architecture), "-")).

%% --- what to compile ---------------------------------------------------------

%% {ok, [#{name, files, flags, cxx_flags}]}: the libraries of the code in
%% Dir. name is the path in the priv directory with no suffix, and flags
%% and cxx_flags are functions of the CPU, for the files of C and of C++.
%% none: no code for this module. {error, Text}: code that it cannot
%% compile.
plan(Dir) ->
    case os:getenv("BEAM_COM_CC") =/= "0" andalso rebar_config(Dir) of
        false -> none;
        {ok, Config} -> plan(Dir, Config);
        {error, _} = E ->
            %% The script can be for something else than C code.
            case filelib:is_dir(filename:join(Dir, "c_src")) of
                true -> E;
                false -> none
            end
    end.

%% {ok, Terms} of rebar.config, [] with no file. rebar3 and Mix then run
%% rebar.config.script, when the package has one: CONFIG has the terms,
%% SCRIPT its path, and its value takes the place of the terms. It runs in
%% the directory of the package, as in Mix. {error, Text}: the script
%% failed.
rebar_config(Dir) ->
    Terms = case file:consult(filename:join(Dir, "rebar.config")) of
                {ok, Ts} -> Ts;
                _ -> []
            end,
    Script = filename:absname(filename:join(Dir, "rebar.config.script")),
    case filelib:is_regular(Script) of
        true ->
            Run = fun() -> file:script(Script, [{'CONFIG', Terms}, {'SCRIPT', Script}]) end,
            try beam_com_elixir:in_dir(Dir, Run) of
                {ok, Value} when is_list(Value) -> {ok, Value};
                {ok, _} -> {error, "rebar.config.script gives no list"};
                {error, Why} -> {error, ["rebar.config.script: ", file:format_error(Why)]}
            catch
                Class:Reason ->
                    {error, io_lib:format("rebar.config.script: ~tp: ~tP", [Class, Reason, 20])}
            end;
        false ->
            {ok, Terms}
    end.

plan(Dir, Config) ->
    case {os:getenv("BEAM_COM_CC"), proplists:get_value(port_specs, Config, [])} of
        {"0", _} -> none;
        {_, [_ | _] = Specs} -> port_specs(Dir, Specs, Config);
        {_, _} ->
            case hook(Config) of
                {make, _} = Make -> Make;
                _ -> c_src(Dir)
            end
    end.

%% How this module compiles the C code of a package with Config: port_specs
%% (the plugin pc has nothing to do), make (a hook), or false.
can_build(Config) ->
    case {os:getenv("BEAM_COM_CC"), proplists:get_value(port_specs, Config, [])} of
        {"0", _} ->
            false;
        {_, [_ | _] = Specs} ->
            is_list(catch_error(fun() -> specs(Specs, Config) end)) andalso port_specs;
        {_, _} ->
            hook(Config) =/= none andalso make
    end.

catch_error(F) ->
    try F() catch throw:{cc, Why} -> {error, Why} end.

port_specs(Dir, Specs, Config) ->
    Plan = fun() ->
                   [L#{files := sources(Dir, P)} || #{files := P} = L <- specs(Specs, Config)]
           end,
    case catch_error(Plan) of
        {error, _} = E -> E;
        [] -> none;
        Libs -> {ok, Libs}
    end.

%% The forms of pc: {Target, Sources}, {ArchRegex, Target, Sources} and
%% {ArchRegex, Target, Sources, Options}, with {env, PortEnv} in Options.
specs(Specs, Config) ->
    Env = proplists:get_value(port_env, Config, []),
    lists:append([spec(S, Env) || S <- Specs]).

spec({Target, Sources}, Env) -> spec({".*", Target, Sources, []}, Env);
spec({Regex, Target, Sources}, Env) -> spec({Regex, Target, Sources, []}, Env);
spec({Regex, Target, Sources, Options}, Env0) ->
    Env = Env0 ++ proplists:get_value(env, Options, []),
    case matches(Regex, "x86_64") orelse matches(Regex, "aarch64") of
        false ->
            [];
        true ->
            Name = case {filename:split(Target), filename:extension(Target)} of
                       {["priv", _ | _], ".so"} ->
                           filename:rootname(string:prefix(Target, "priv/"));
                       _ ->
                           throw({cc, io_lib:format("~ts is not a NIF library in priv/", [Target])})
                   end,
            [throw({cc, io_lib:format("it needs the library ~ts of the computer", [L])})
             || "-l" ++ L <- flags("x86_64", Env),
                not lists:member(L, ["ei", "erl_interface", "c", "m", "pthread", "dl", "rt",
                                     "stdc++", "c++"])],
            %% re2 makes this file with a script and the compiler of the
            %% computer.
            [throw({cc, io_lib:format("it links the file ~ts, which the package makes itself", [F])})
             || F <- flags("x86_64", Env), lists:member(filename:extension(F), [".a", ".o", ".so"]),
                hd(F) =/= $-],
            [#{name => Name, files => Sources,
               flags => fun(Arch) -> [F || F <- flags(Arch, Env), for_tcc(F)] end,
               cxx_flags => fun(Arch) -> flags(Arch, Env, ["CXXFLAGS", "DRV_CFLAGS", "DRV_CXXFLAGS"]) end}]
    end;
spec(Other, _Env) ->
    throw({cc, io_lib:format("a port_specs entry of another form: ~tP", [Other, 10])}).

matches(Regex, Arch) ->
    re:run(?SYSTEM(Arch), Regex, [{capture, none}]) =:= match.

sources(Dir, Patterns) ->
    Files = lists:append([case filelib:wildcard(P, Dir) of
                              [] -> throw({cc, io_lib:format("no file ~ts", [P])});
                              Fs -> Fs
                          end || P <- Patterns]),
    lists:uniq(Files).

%% The words of CFLAGS, DRV_CFLAGS, LDFLAGS, DRV_LDFLAGS and EXE_CFLAGS
%% of port_env for the CPU Arch. An entry is {Name, Value} or {ArchRegex,
%% Name, Value}. $NAME and ${NAME} in a value: the value before it.
flags(Arch, Env) ->
    flags(Arch, Env, ["CFLAGS", "DRV_CFLAGS", "LDFLAGS", "DRV_LDFLAGS"]).

%% The same for the variables Names.
flags(Arch, Env, Names) ->
    Values = lists:foldl(
               fun({Name, Value}, Acc) -> Acc#{Name => expand(Value, Acc)};
                  ({Regex, Name, Value}, Acc) ->
                       case matches(Regex, Arch) of
                           true -> Acc#{Name => expand(Value, Acc)};
                           false -> Acc
                       end;
                  (_, Acc) -> Acc
               end, #{}, Env),
    lists:append([words(maps:get(N, Values, "")) || N <- Names]).

expand(Value, Values) ->
    case re:run(Value, "\\$(?:(\\w+)|\\{(\\w+)\\})", [{capture, all, list}]) of
        {match, [Whole | Names]} ->
            Name = lists:last(Names),
            [Before, After] = string:split(Value, Whole),
            Before ++ maps:get(Name, Values, "") ++ expand(After, Values);
        nomatch ->
            Value
    end.

%% The words of a line of flags, with the quotes of a shell. "-I DIR" and
%% "-D NAME" are one word here.
words(Line) -> joined(words(Line, [], none, [])).

words([], [], _, Acc) -> lists:reverse(Acc);
words([], Word, _, Acc) -> lists:reverse([lists:reverse(Word) | Acc]);
words([Q | T], Word, Q, Acc) -> words(T, Word, none, Acc);
words([C | T], Word, none, Acc) when C =:= $"; C =:= $' -> words(T, Word, C, Acc);
words([$\\, C | T], Word, Q, Acc) when Q =/= $' -> words(T, [C | Word], Q, Acc);
words([C | T], [], none, Acc) when C =:= $\s; C =:= $\t; C =:= $\n -> words(T, [], none, Acc);
words([C | T], Word, none, Acc) when C =:= $\s; C =:= $\t; C =:= $\n ->
    words(T, [], none, [lists:reverse(Word) | Acc]);
words([C | T], Word, Q, Acc) -> words(T, [C | Word], Q, Acc).

joined([F, V | T]) when F =:= "-I"; F =:= "-D"; F =:= "-U"; F =:= "-l"; F =:= "-L" ->
    [F ++ V | joined(T)];
joined([F | T]) -> [F | joined(T)];
joined([]) -> [].

%% The flags that change the meaning of the code. The others are for the
%% warnings, the optimizer or the linker of another compiler.
for_tcc("-I" ++ _) -> true;
for_tcc("-D" ++ _) -> true;
for_tcc("-U" ++ _) -> true;
for_tcc("-std=" ++ _) -> true;
for_tcc(_) -> false.

%% A folder c_src with no build file. A file with ERL_NIF_INIT gives its
%% name to a library, and each library has the files with no ERL_NIF_INIT.
c_src(Dir) ->
    Build = [F || Pattern <- ?BUILD_FILES, D <- ["", "c_src/"],
                  F <- filelib:wildcard(D ++ Pattern, Dir)],
    Files = filelib:wildcard("c_src/*.c", Dir)
        ++ [F || F <- filelib:wildcard("c_src/*", Dir), is_cxx(F)],
    {Inits, Others} = lists:partition(fun(F) -> nif_init(filename:join(Dir, F)) end, Files),
    case {Build, Inits} of
        {[], [_ | _]} ->
            %% This form has no place for options: C++20, as in GCC 16.
            {ok, [#{name => filename:rootname(filename:basename(F)), files => [F | Others],
                    flags => fun(_Arch) -> ["-Ic_src"] end,
                    cxx_flags => fun(_Arch) -> ["-Ic_src", "-std=gnu++20"] end} || F <- Inits]};
        _ ->
            none
    end.

is_cxx(File) -> lists:member(filename:extension(File), ?CXX).

nif_init(File) ->
    case file:read_file(File) of
        {ok, Bin} ->
            re:run(Bin, "^[ \\t]*ERL_NIF_INIT[ \\t]*\\(", [multiline, {capture, none}]) =:= match;
        {error, _} ->
            false
    end.

%% --- the compiler ------------------------------------------------------------

compile(Name, Dir, Lib, Arch, Out, Dep) ->
    {Status, Text0} = cc(Dir, Lib, Arch, Out, []),
    %% The C code is for a long of 64 bits: it gets one, when it compiles
    %% with it.
    Out64 = Out ++ ".long64",
    case is_long(Text0) andalso cc(Dir, Lib, Arch, Out64, ["-mlong64"]) of
        {0, Text64} ->
            ok = file:rename(Out64, Out),
            result(Name, 0, Text64, Dep);
        _ ->
            result(Name, Status, Text0, Dep)
    end.

%% The result of the compiler for the NIF of Name: ok, or {error, Text}.
result(Name, 0, Text, Dep) ->
    Dep orelse Text =:= <<>> orelse io:put_chars(standard_error, Text),
    [io:format(standard_error, "~ts: warning: the C code of ~ts ~ts~n",
               [beam_com_make:name(), Name, Note])
     || Dep, Note <- [note(Text)], Note =/= none],
    ok;
result(_Name, _Status, Text, _Dep) ->
    {error, message(Text)}.

%% Runs the compiler for the file Out: {Status, Text}, what it writes. No
%% file when Status is not 0.
cc(Dir, #{files := Files, flags := Flags} = Lib, Arch, Out, Options) ->
    Clang = lists:any(fun is_cxx/1, Files) orelse os:getenv("BEAM_COM_CC") =:= "clang",
    case compiler(Arch) of
        false ->
            {1, <<"this beam.com has no C compiler">>};
        _ when Clang, Arch =/= ?EDGE ->
            cxx(Dir, Lib, Arch, Out, []);
        Tcc ->
            %% A function with no declaration is a name that no library has,
            %% so the NIF would not load. Not -w for a package: it hides
            %% this error too. For wcc it is an error always.
            No = case Arch of
                     ?EDGE -> "-w";
                     _ -> "-Werror=implicit-function-declaration"
                 end,
            Args = ["-shared", "-o", filename:absname(Out), No] ++ Options ++ Flags(Arch) ++ Files,
            case [F || F <- Files, is_cxx(F)] of
                [] ->
                    case run(Tcc, Args, [], Dir) of
                        {0, _} = Ok ->
                            Ok;
                        {_, Text} = Result ->
                            _ = file:delete(Out),
                            Error = message(Text),
                            case Arch =/= ?EDGE andalso needs_clang(Error) andalso beam_com_cxx:get() of
                                false -> Result;
                                {ok, _} -> cxx(Dir, Lib, Arch, Out, [{"BEAM_COM_CC", "clang"}]);
                                {error, Why} -> {1, unicode:characters_to_binary([Error, ": ", Why])}
                            end
                    end;
                [F | _] ->
                    {1, iolist_to_binary([F, " is C++ code, and the compiler of beam.com for "
                                          "WebAssembly takes C"])}
            end
    end.

%% The same for a library with C++ code, with the tools of a Makefile
%% (c_src/cosmo/beam_com_cc.c): an object of each file, more than one file
%% at the same time, and then the library. Env: more variables for the tools.
cxx(Dir, #{files := Files, flags := Flags, cxx_flags := CxxFlags}, Arch, Out, Env0) ->
    maybe
        {ok, Vars} ?= beam_com_cxx:get(),
        {ok, Links} ?= beam_com_cc_make:links(),
        Env = [{"BEAM_COM_CC_ARCH", Arch} | Env0 ++ Vars],
        Tool = fun(Name, Args) -> run(filename:join(Links, Name), Args, Env, Dir) end,
        Tmp = filename:absname(Out) ++ ".objects",
        ok = filelib:ensure_path(Tmp),
        try
            Objects = [{F, filename:join(Tmp, integer_to_list(N) ++ ".o")}
                       || {N, F} <- lists:enumerate(Files)],
            Compile = fun({F, O}) ->
                              case is_cxx(F) of
                                  true -> Tool("c++", CxxFlags(Arch) ++ ["-c", F, "-o", O]);
                                  false -> Tool("cc", Flags(Arch) ++ ["-c", F, "-o", O])
                              end
                      end,
            Texts = parallel(Compile, Objects, erlang:system_info(schedulers_online)),
            case [Result || {Status, _} = Result <- Texts, Status =/= 0] of
                [Failed | _] ->
                    Failed;
                [] ->
                    {Status, Text} = Tool("c++", ["-shared", "-o", filename:absname(Out)
                                                  | [O || {_, O} <- Objects]]),
                    Status =:= 0 orelse file:delete(Out),
                    {Status, iolist_to_binary([[T || {_, T} <- Texts], Text])}
            end
        after
            file:del_dir_r(Tmp)
        end
    else
        {error, Why} -> {1, unicode:characters_to_binary(Why)}
    end.

%% [F(X)], with at most N at the same time.
parallel(F, Xs, N) ->
    {Now, Later} = lists:split(min(N, length(Xs)), Xs),
    parallel(F, [start(F, X) || X <- Now], Later, []).

parallel(_F, [], [], Acc) ->
    lists:reverse(Acc);
parallel(F, [Ref | Refs], Later, Acc) ->
    Result = receive
                 {'DOWN', Ref, process, _, {done, R}} -> R;
                 {'DOWN', Ref, process, _, Reason} -> {1, iolist_to_binary(io_lib:format("~tP", [Reason, 20]))}
             end,
    {New, Rest} = lists:split(min(1, length(Later)), Later),
    parallel(F, Refs ++ [start(F, X) || X <- New], Rest, [Result | Acc]).

start(F, X) ->
    {_, Ref} = spawn_monitor(fun() -> exit({done, F(X)}) end),
    Ref.

run(Program, Args, Env, Dir) ->
    Port = open_port({spawn_executable, Program}, [{args, Args}, {env, Env}, {cd, Dir}, exit_status,
                                                   stderr_to_stdout, binary, hide]),
    output(Port, []).

%% The error Text of TinyCC is about something that clang has: an integer of
%% 128 bits, a complex number, a vector type, a header with the instructions
%% of a CPU, or a builtin function. Another error of the code is the same with clang.
needs_clang(Text) ->
    re:run(Text, "the type '__int128' is not|'struct __u?int128__'"
                 "|_Complex is not yet|'__complex__' undeclared"
                 "|the attribute '(vector_size|ext_vector_type|mode \\(TI\\))' is not"
                 "|include file '(\\w*intrin|arm_neon|arm_acle|cpuid)\\.h' not found"
                 "|declaration of function '(__builtin_\\w+|v\\w+_[usfp]\\d+)'",
           [{capture, none}]) =:= match.

%% What does not work at the edge in C code that compiles (the warnings of
%% wcc), as a text after the name of the package, or none:
%%
%%   - It calls a function that no library at the edge has. The rest of the
%%     NIF works.
%%   - It is for systems where a long has 64 bits, and it does not compile
%%     with a long of 64 bits (compile/6), or it gives one to a function of
%%     the C library that takes 32 bits.
note(Text) ->
    Calls = found(Text, "^warning: (\\S+) does not exist in WebAssembly"),
    Longs = longs(Text),
    Notes = [["calls functions that do not exist at the edge: ", lists:join(", ", Calls),
              ". Such a call stops there with an error"] || Calls =/= []]
        ++ [["puts a value of 64 bits into a long, which has 32 bits at the edge (", hd(Longs),
             "). Its results can be wrong there"] || Longs =/= []],
    case Notes of
        [] -> none;
        _ -> lists:join(". It ", Notes)
    end.

%% The C code puts a value of 64 bits into a long of 32 bits. The compiler
%% can also have an error there, for example for two equal cases of a switch.
is_long(Text) -> longs(Text) =/= [].

longs(Text) -> found(Text, "([^/\\\\\\s:]+:\\d+): warning: a `long' has 32 bits").

found(Text, Pattern) ->
    case re:run(Text, Pattern, [global, multiline, {capture, all_but_first, binary}]) of
        {match, Found} -> lists:usort(lists:append(Found));
        nomatch -> []
    end.

%% The program of the compiler for Arch: of this beam_com, else of the zip
%% (the unit tests run another copy of this application).
compiler(Arch) ->
    Dirs = [persistent_term:get({beam_com_mix, priv}, beam_com_make:priv()),
            "/zip/lib/beam_com/priv"],
    Program = case Arch of
                  ?EDGE -> "wcc";
                  _ -> "tcc-" ++ Arch
              end,
    case [P || D <- Dirs, P <- [filename:join([D, "cc", Program])], filelib:is_regular(P)] of
        [Path | _] -> Path;
        [] -> false
    end.

output(Port, Acc) ->
    receive
        {Port, {data, Data}} -> output(Port, [Acc, Data]);
        {Port, {exit_status, Status}} -> {Status, iolist_to_binary(Acc)}
    after ?TIMEOUT ->
            port_close(Port),
            {1, <<"the compiler did not end">>}
    end.

%% The first error of the compiler, without the lines before it (the
%% include files and the warnings).
message(Text) ->
    Lines = binary:split(Text, [<<"\n">>, <<"\r\n">>], [global, trim_all]),
    case [L || L <- Lines, binary:match(L, <<"error:">>) =/= nomatch] of
        [Line | _] -> Line;
        [] -> Text
    end.

%% --- the files -----------------------------------------------------------------

%% The files that a library comes from: its sources, the other files of
%% their folders (the headers), rebar.config and its script.
inputs(Dir, #{files := Files}) ->
    Dirs = lists:usort([filename:dirname(F) || F <- Files]),
    Heads = [F || D <- Dirs, F <- filelib:wildcard(filename:join(D, "*"), Dir)],
    [F || N <- lists:usort(Files ++ Heads ++ ["rebar.config", "rebar.config.script"]),
          F <- [filename:join(Dir, N)],
          filelib:is_regular(F)].

fresh(Path, Inputs) ->
    case filelib:last_modified(Path) of
        0 -> false;
        Time -> lists:all(fun(F) -> filelib:last_modified(F) < Time end, Inputs)
    end.
