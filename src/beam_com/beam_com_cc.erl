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
%% The code of a project or a package is (plan/1):
%%
%%   1. port_specs of rebar.config, the option of the rebar3 plugin pc:
%%      the files and the name of each library. port_env gives the flags.
%%   2. With no port_specs and no build file (?BUILD_FILES): each file
%%      c_src/NAME.c with ERL_NIF_INIT is the library priv/NAME, with the
%%      other files of c_src/*.c.
%%
%% TinyCC compiles C. C++ code, and code that needs a library of the
%% computer, gives a warning for a package, and an error for the project
%% (a warning when its priv directory has the library of another build).
%% BEAM_COM_CC=0 turns this module off.
-module(beam_com_cc).

-export([nifs/3, plan/1, plan/2, can_build/1, write/4]).

-ifdef(TEST).
-export([flags/2, words/1, inputs/2, fresh/2]).
-endif.

-include_lib("kernel/include/file.hrl").

%% A project with one of these files says itself how to compile its code.
-define(BUILD_FILES, ["[Mm]akefile*", "GNUmakefile", "*.mk", "CMakeLists.txt", "configure", "*.sh",
                      "build.zig", "meson.build", "binding.gyp"]).
%% The system that the libraries are for, in the form of the regular
%% expressions of port_specs and port_env.
-define(SYSTEM(Arch), Arch ++ "-unknown-linux-gnu-64-unix").
-define(ARCHS, ["x86_64", "aarch64"]).
-define(TIMEOUT, 600000).

%% The libraries of the C code of the application Name in Dir, for its priv
%% directory: [{File, Data}]. Options: dep (true: a problem is a warning),
%% and config (the terms of rebar.config, when the caller has them).
nifs(Name, Dir, Options) ->
    Dep = maps:get(dep, Options, false),
    case linked(Name) orelse plan_of(Dir, Options) of
        true ->
            [];
        {ok, Libs} ->
            Tmp = beam_com_build:temp_dir("cc"),
            try
                [{Out, Data} || Lib <- Libs, Arch <- archs(),
                                {ok, Out, Data} <- [library(Name, Dir, Lib, Arch, Tmp, Dep)]]
            after
                file:del_dir_r(Tmp)
            end;
        {error, Why} ->
            problem(Dep, Name, any, Why),
            [];
        none ->
            []
    end.

library(Name, Dir, #{name := Lib} = L, Arch, Tmp, Dep) ->
    Out = Lib ++ "." ++ Arch ++ ".so",
    Path = filename:join(Tmp, Out),
    ok = filelib:ensure_dir(Path),
    case compile(Dir, L, Arch, Path, Dep) of
        ok -> {ok, Data} = file:read_file(Path), {ok, Out, Data};
        {error, Why} ->
            problem(Dep orelse built(filename:join(Dir, "priv"), Lib), Name, Arch, Why),
            error
    end.

%% The same for the tools of Elixir: the libraries go into Priv, the priv
%% directory of the application in the build path. A library that is newer
%% than its files stays.
write(Name, Dir, Priv, Options) ->
    Dep = maps:get(dep, Options, false),
    case linked(Name) orelse plan_of(Dir, Options) of
        true ->
            ok;
        {ok, Libs} ->
            Made = [Out || #{name := Lib} = L <- Libs, Arch <- archs(),
                           Out <- [Lib ++ "." ++ Arch ++ ".so"],
                           Path <- [filename:join(Priv, Out)],
                           not fresh(Path, inputs(Dir, L)),
                           ok =:= filelib:ensure_dir(Path),
                           case compile(Dir, L, Arch, Path, Dep) of
                               ok -> true;
                               {error, Why} ->
                                   problem(Dep orelse built(Priv, Lib), Name, Arch, Why),
                                   false
                           end],
            Made =:= [] orelse
                io:format("beam.com: compiled the C code of ~ts: ~ts~n",
                          [Name, lists:join(", ", Made)]),
            ok;
        {error, Why} ->
            problem(Dep, Name, any, Why);
        none ->
            ok
    end.

plan_of(Dir, #{config := Config}) -> plan(Dir, Config);
plan_of(Dir, _Options) -> plan(Dir).

%% Priv has the library Lib of another build: a compiler of the computer,
%% or a file of the project.
built(Priv, Lib) -> filelib:wildcard(Lib ++ ".{so,dll,wasm,x86_64.o,aarch64.o}", Priv) =/= [].

%% beam.com has the NIF of the package: ERTS finds it before a file.
linked(Name) -> lists:member(Name, beam_com_mix:linked()).

problem(true, Name, Arch, Why) ->
    {For, Where} = case Arch of
                       any -> {"", ""};
                       _ -> {" for " ++ Arch, " on that CPU"}
                   end,
    io:format(standard_error, "~ts: warning: the C code of ~ts is not compiled~ts, so its NIF "
              "does not load~ts: ~ts~n", [beam_com:name(), Name, For, Where, Why]);
problem(false, _Name, any, Why) ->
    throw({error, "the C code: ~ts", [Why]});
problem(false, _Name, Arch, Why) ->
    throw({error, "the C code, for ~ts: ~ts", [Arch, Why]}).

%% The CPUs of a build: both for a program of -o, else the CPU of the
%% computer (beam_com_rustler:platforms/1).
archs() ->
    case beam_com_rustler:all_platforms() of
        true -> ?ARCHS;
        false -> [hd(string:split(erlang:system_info(system_architecture), "-"))]
    end.

%% --- what to compile ---------------------------------------------------------

%% {ok, [#{name, files, flags}]}: the libraries of the code in Dir. name
%% is the path in the priv directory with no suffix, and flags is a
%% function of the CPU. none: no code for this module. {error, Text}: code
%% that it cannot compile.
plan(Dir) ->
    Config = case file:consult(filename:join(Dir, "rebar.config")) of
                 {ok, Terms} -> Terms;
                 _ -> []
             end,
    plan(Dir, Config).

plan(Dir, Config) ->
    case {os:getenv("BEAM_COM_CC"), proplists:get_value(port_specs, Config, [])} of
        {"0", _} -> none;
        {_, [_ | _] = Specs} -> port_specs(Dir, Specs, Config);
        {_, _} -> c_src(Dir)
    end.

%% True when this module compiles all the port_specs of Config, so the
%% plugin pc has nothing to do.
can_build(Config) ->
    case {os:getenv("BEAM_COM_CC"), proplists:get_value(port_specs, Config, [])} of
        {"0", _} -> false;
        {_, [_ | _] = Specs} -> is_list(catch_error(fun() -> specs(Specs, Config) end));
        {_, _} -> false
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
            [throw({cc, [F, " is C++ code, and the compiler of beam.com takes C"]})
             || F <- Sources, lists:member(filename:extension(F), [".cc", ".cpp", ".cxx", ".C"])],
            Name = case {filename:split(Target), filename:extension(Target)} of
                       {["priv", _ | _], ".so"} ->
                           filename:rootname(string:prefix(Target, "priv/"));
                       _ ->
                           throw({cc, io_lib:format("~ts is not a NIF library in priv/", [Target])})
                   end,
            [throw({cc, io_lib:format("it needs the library ~ts of the computer", [L])})
             || "-l" ++ L <- flags("x86_64", Env),
                not lists:member(L, ["ei", "erl_interface", "c", "m", "pthread", "dl", "rt"])],
            [#{name => Name, files => Sources,
               flags => fun(Arch) -> [F || F <- flags(Arch, Env), for_tcc(F)] end}]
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
    Values = lists:foldl(
               fun({Name, Value}, Acc) -> Acc#{Name => expand(Value, Acc)};
                  ({Regex, Name, Value}, Acc) ->
                       case matches(Regex, Arch) of
                           true -> Acc#{Name => expand(Value, Acc)};
                           false -> Acc
                       end;
                  (_, Acc) -> Acc
               end, #{}, Env),
    lists:append([words(maps:get(N, Values, ""))
                  || N <- ["CFLAGS", "DRV_CFLAGS", "LDFLAGS", "DRV_LDFLAGS"]]).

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
    Files = filelib:wildcard("c_src/*.c", Dir),
    {Inits, Others} = lists:partition(fun(F) -> nif_init(filename:join(Dir, F)) end, Files),
    case {Build, Inits} of
        {[], [_ | _]} ->
            {ok, [#{name => filename:basename(F, ".c"), files => [F | Others],
                    flags => fun(_Arch) -> ["-Ic_src"] end} || F <- Inits]};
        _ ->
            none
    end.

nif_init(File) ->
    case file:read_file(File) of
        {ok, Bin} ->
            re:run(Bin, "^[ \\t]*ERL_NIF_INIT[ \\t]*\\(", [multiline, {capture, none}]) =:= match;
        {error, _} ->
            false
    end.

%% --- the compiler ------------------------------------------------------------

compile(Dir, #{files := Files, flags := Flags}, Arch, Out, Dep) ->
    %% A function with no declaration is a name that no library has, so the
    %% NIF would not load. Not -w for a package: it hides this error too.
    Args = ["-shared", "-o", filename:absname(Out), "-Werror=implicit-function-declaration"]
        ++ Flags(Arch) ++ Files,
    case compiler(Arch) of
        false ->
            {error, "this beam.com has no C compiler"};
        Tcc ->
            Port = open_port({spawn_executable, Tcc}, [{args, Args}, {cd, Dir}, exit_status,
                                                       stderr_to_stdout, binary, hide]),
            case output(Port, []) of
                {0, Text} ->
                    Dep orelse Text =:= <<>> orelse io:put_chars(standard_error, Text),
                    ok;
                {_, Text} ->
                    _ = file:delete(Out),
                    {error, message(Text)}
            end
    end.

%% The program of the compiler for Arch: of this beam_com, else of the zip
%% (the unit tests run another copy of this application).
compiler(Arch) ->
    Dirs = [persistent_term:get({beam_com_mix, priv}, beam_com_make:priv()),
            "/zip/lib/beam_com/priv"],
    case [P || D <- Dirs, P <- [filename:join([D, "cc", "tcc-" ++ Arch])], filelib:is_regular(P)] of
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
%% their folders (the headers) and rebar.config.
inputs(Dir, #{files := Files}) ->
    Dirs = lists:usort([filename:dirname(F) || F <- Files]),
    Heads = [F || D <- Dirs, F <- filelib:wildcard(filename:join(D, "*"), Dir)],
    [F || N <- lists:usort(Files ++ Heads ++ ["rebar.config"]), F <- [filename:join(Dir, N)],
          filelib:is_regular(F)].

fresh(Path, Inputs) ->
    case filelib:last_modified(Path) of
        0 -> false;
        Time -> lists:all(fun(F) -> filelib:last_modified(F) < Time end, Inputs)
    end.
