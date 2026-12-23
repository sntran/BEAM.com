%% The C code of a NIF with a Makefile, compiled with the tools in the zip
%% of beam.com (docs/NIFS.md, "C code of a project"): GNU Make, TinyCC, and
%% the small tools of c_src/cosmo/beam_com_cc.c. beam_com_cc has the rules
%% for the other forms of C code, and calls this module.
%%
%% make runs in a copy of the package, one copy for each CPU:
%%
%%   - The objects of the two CPUs, and the objects of a compiler of the
%%     computer, do not mix.
%%   - The source of the package does not change.
%%   - The copy keeps the times of the files, so make compiles only what
%%     changed when the copy stays (beam_com_cc:write/4).
%%
%% The libraries that make writes into priv/ of the copy, or into priv/ of
%% MIX_APP_PATH, are the result, when they are shared objects of Linux for
%% the CPU. The first directory of PATH has the tools, and "uname" there
%% says Linux: a Makefile then takes its flags for Linux on each system. sh,
%% mkdir, cp and the other programs of the recipes are the ones of the
%% system, and on Windows the ones of c_src/cosmo/beam_com_sh.c.
-module(beam_com_cc_make).

-export([build/3]).

-ifdef(TEST).
-export([sync/2, replace/2, libraries/2, message/1]).
-endif.

-include_lib("kernel/include/file.hrl").

%% The names that a copy does not have: the output of the tools, the deps,
%% and the objects and libraries of another compiler.
-define(SKIP_DIRS, [".git", ".hg", "_build", "deps", "node_modules", "assets", "cover", "doc",
                    ".elixir_ls", ".expert", "ebin", "beam_com_cc"]).
-define(SKIP_SUFFIXES, [".o", ".so", ".d", ".dylib", ".dll", ".obj", ".beam"]).
-define(TIMEOUT, 1800000).

%% Runs make for the CPU Arch in the directory Tree (the copy, new or of an
%% earlier build). What:
%%   root      the directory of the package
%%   name      the name of its copy, because a Makefile can use the name of
%%             the directory for the library (default: the name of root)
%%   cwd       the directory of make, in root (default: root)
%%   args      the arguments of make
%%   env       the variables of make, [{Name, Value}]
%%   app_path  the MIX_APP_PATH of the caller, for the values of env
%% {ok, [{NAME, Data}], none} (NAME: the path in priv/ without ".so"), or
%% {error, Text}. make goes on after an error (-k), because some packages
%% also make a program for a port, and the compiler makes only libraries:
%% {ok, Libraries, Text}, with the error.
build(#{root := Root0} = What, Arch, Tree0) ->
    Root = filename:absname(Root0),
    Tree = filename:absname(Tree0),
    Src = filename:join(Tree, maps:get(name, What, filename:basename(Root))),
    App = filename:join(Tree, "mix_app"),
    Cwd = filename:absname(maps:get(cwd, What, Root), Root),
    case links() of
        {error, _} = E ->
            E;
        {ok, Links} ->
            Changed = sync(Root, Src),
            ok = filelib:ensure_path(filename:join(App, "priv")),
            Paths = [{P, To} || {P, To} <- [{maps:get(app_path, What, ""), App}, {Root, Src}], P =/= ""],
            Env = env(Arch, Links, App, [{N, replace(V, Paths)} || {N, V} <- maps:get(env, What, [])]),
            Args = [replace(A, Paths) || A <- maps:get(args, What, [])],
            Libs = fun() ->
                           libraries([filename:join(Src, "priv"), filename:join(App, "priv")], Arch)
                   end,
            %% A run that worked with the same files, arguments and
            %% beam.com does not run again.
            Stamp = filename:join(Tree, "stamp"),
            Key = term_to_binary({Args, Env, application:get_key(beam_com, vsn)}),
            case Changed =:= 0 andalso file:read_file(Stamp) =:= {ok, Key} andalso Libs() of
                [_ | _] = Old ->
                    {ok, Old, none};
                _ ->
                    _ = file:delete(Stamp),
                    {Status, Text} = run(filename:join(Links, "make"),
                                         ["-k"] ++ shell(Links) ++ Args, Env, replace(Cwd, Paths)),
                    case Libs() of
                        [_ | _] = New when Status =:= 0 ->
                            ok = file:write_file(Stamp, Key),
                            {ok, New, none};
                        [_ | _] = New ->
                            {ok, New, message(Text)};
                        [] when Status =:= 0 ->
                            {error, ["make made no NIF library in priv/", last_line(Text)]};
                        [] ->
                            {error, message(Text)}
                    end
            end
    end.

%% --- the tools ----------------------------------------------------------------

%% The directory with the names of the tools, which this beam.com makes in
%% its cache (cc_links() of c_src/cosmo/beam_com.c).
links() ->
    case run("/zip/bin/cc_links", [], [], ".") of
        %% The last line: with BEAM_COM_VERBOSE=1, more lines come first.
        {0, Out} -> {ok, lists:last(string:lexemes(unicode:characters_to_list(Out), "\r\n"))};
        {_, Out} -> {error, string:trim(Out)}
    end.

%% The shell of the recipes, when the directory has one: make does not take
%% it from the environment.
shell(Links) ->
    Shell = filename:join(Links, "sh"),
    ["SHELL=" ++ Shell || filelib:is_regular(Shell)].

run(Program, Args, Env, Cwd) ->
    Port = open_port({spawn_executable, Program},
                     [{args, Args}, {env, Env}, {cd, Cwd}, exit_status, stderr_to_stdout, binary,
                      hide]),
    output(Port, []).

output(Port, Acc) ->
    receive
        {Port, {data, Data}} -> output(Port, [Acc, Data]);
        {Port, {exit_status, Status}} -> {Status, iolist_to_binary(Acc)}
    after ?TIMEOUT ->
            port_close(Port),
            {1, <<"make did not end">>}
    end.

%% The variables: the ones of elixir_make and erlang.mk, then Env, then the
%% ones of the tools.
env(Arch, Links, App, Env) ->
    Erts = filename:join(code:root_dir(), "erts-" ++ erlang:system_info(version)),
    Usr = filename:join(code:root_dir(), "usr"),
    Include = filename:join(Erts, "include"),
    Default = [{"MIX_TARGET", "host"}, {"MIX_ENV", "prod"}, {"MIX_APP_PATH", App},
               {"MIX_BUILD_PATH", App}, {"MIX_COMPILE_PATH", filename:join(App, "ebin")},
               {"ERL_EI_LIBDIR", filename:join(Usr, "lib")},
               {"ERL_EI_INCLUDE_DIR", filename:join(Usr, "include")},
               {"ERL_INTERFACE_LIB_DIR", filename:join(Usr, "lib")},
               {"ERL_INTERFACE_INCLUDE_DIR", filename:join(Usr, "include")},
               {"ERTS_INCLUDE_DIR", Include}, {"ERLANG_INCLUDE_DIR", Include}],
    Tools = [{"PATH", Links ++ ":" ++ os:getenv("PATH", "/usr/bin:/bin")},
             {"BEAM_COM_CC_ARCH", Arch}, {"CC", "cc"}, {"CXX", "c++"}, {"AR", "ar"}, {"LD", "cc"},
             {"RANLIB", "ranlib"}, {"STRIP", "strip"}, {"MAKE", false}, {"MAKEFLAGS", false},
             {"MFLAGS", false}, {"MAKELEVEL", false}],
    lists:foldl(fun({N, _} = V, Acc) -> lists:keystore(N, 1, Acc, V) end, Default, Env ++ Tools).

%% Text, with each path From as To, for [{From, To}]. The first path of the
%% list wins, and no path changes the new text: the copy can be in the
%% build path in root. A path starts at the start of a word or after an
%% option (-I/app), and ends at the end of a name: with root /app,
%% /srv/app and /apple stay.
replace(Text, []) ->
    unicode:characters_to_list(Text);
replace(Text, Paths) ->
    Names = lists:join("|", [["\\Q", From, "\\E"] || {From, _} <- Paths]),
    Pattern = ["(?<=^|[\\s\"'=:,;(]|-[A-Za-z])(?:", Names, ")(?![\\w.+@~-])"],
    re:replace(Text, Pattern,
               fun(Path, _) -> element(2, lists:keyfind(unicode:characters_to_list(Path), 1, Paths)) end,
               [global, unicode, {return, list}]).

%% --- the copy -----------------------------------------------------------------

%% To gets each file of From that is new or changed, with its time and mode.
%% The number of these files.
sync(From, To) ->
    ok = filelib:ensure_path(To),
    {ok, Names} = file:list_dir(From),
    lists:sum([sync(N, filename:join(From, N), filename:join(To, N)) || N <- Names]).

sync(Name, From, To) ->
    case file:read_file_info(From, [{time, posix}]) of
        {ok, #file_info{type = directory}} ->
            case lists:member(Name, ?SKIP_DIRS) of
                true -> 0;
                false -> sync(From, To)
            end;
        {ok, #file_info{type = regular} = Info} ->
            case lists:member(filename:extension(Name), ?SKIP_SUFFIXES) of
                true -> 0;
                false -> copy(From, Info, To)
            end;
        _ ->
            %% A link to nothing, or a socket.
            0
    end.

copy(From, #file_info{size = Size, mtime = Time, mode = Mode}, To) ->
    case file:read_file_info(To, [{time, posix}]) of
        {ok, #file_info{size = Size, mtime = Time}} ->
            0;
        _ ->
            _ = file:delete(To),
            {ok, _} = file:copy(From, To),
            %% The owner can write the copy: a Makefile can change it.
            ok = file:write_file_info(To, #file_info{mode = Mode bor 8#600, mtime = Time,
                                                     atime = Time}, [{time, posix}]),
            1
    end.

%% The shared objects of Linux for Arch in Dirs, or for wasm32 the modules
%% of WebAssembly with the same names: [{NAME, Data}].
libraries(Dirs, Arch) ->
    lists:ukeysort(1, [{filename:rootname(F), Data}
                       || D <- Dirs, F <- filelib:wildcard("**/*.so", D),
                          {ok, Data} <- [file:read_file(filename:join(D, F))],
                          is_library(Data, Arch)]).

is_library(<<16#7F, "ELF", _:12/binary, 3:16/little, 62:16/little, _/binary>>, "x86_64") -> true;
is_library(<<16#7F, "ELF", _:12/binary, 3:16/little, 183:16/little, _/binary>>, "aarch64") -> true;
is_library(<<0, "asm", 1:32/little, _/binary>>, "wasm32") -> true;
is_library(_, _) -> false.

%% --- the messages ---------------------------------------------------------------

%% The first error of a compiler, else the last line of make that names a
%% problem.
message(Text) ->
    Lines = [L || L <- binary:split(Text, [<<"\n">>, <<"\r\n">>], [global, trim_all]),
                  re:run(L, "^make.*(ing directory|because of errors)", [{capture, none}]) =:= nomatch],
    case [L || L <- Lines, binary:match(L, <<"error:">>) =/= nomatch] of
        [Line | _] -> Line;
        [] when Lines =:= [] -> <<"make did not work">>;
        [] -> lists:last(Lines)
    end.

last_line(Text) ->
    case binary:split(Text, <<"\n">>, [global, trim_all]) of
        [] -> "";
        Lines -> [": ", lists:last(Lines)]
    end.
