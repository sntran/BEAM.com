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
%%   - make does not find the files of an earlier build. A run with the
%%     same files, arguments and beam.com gives the libraries of the last
%%     one that worked (beam_com_cc:write/4). After a change, the copy is
%%     new.
%%   - Its path has no space and no other character with a meaning in a
%%     Makefile, so a project in "My Projects" works too (work_dir/1).
%%
%% The libraries that make writes into priv/ of the copy, or into priv/ of
%% MIX_APP_PATH, are the result, when they are shared objects of Linux for
%% the CPU. The first directory of PATH has the tools, and "uname" there
%% says Linux: a Makefile then takes its flags for Linux on each system. sh,
%% mkdir, cp and the other programs of the recipes are the ones of the
%% system, and on Windows the ones of c_src/cosmo/beam_com_sh.c.
-module(beam_com_cc_make).

-export([build/3, links/0]).

-ifdef(TEST).
-export([files/1, copy/3, replace/2, libraries/2, shell/1, make_flags/1,
         message/1, work_dir/1]).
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
%%   mix       the tasks of Mix that run make, in place of args and cwd: the
%%             compilers that mix.exs of the package defines
%%   app_path  the MIX_APP_PATH of the caller, for the values of env
%% {ok, [{NAME, Data}], none} (NAME: the path in priv/ without ".so"), or
%% {error, Text}. make goes on after an error (-k), because some packages
%% also make a program for a port, and the compiler makes only libraries:
%% {ok, Libraries, Text}, with the error. {ok, [], none}: the tasks of mix
%% worked and made no library.
build(#{root := Root0} = What, Arch, Tree0) ->
    Root = filename:absname(Root0),
    Tree = filename:absname(Tree0),
    case links() of
        {error, _} = E ->
            E;
        {ok, Links} ->
            Files = files(Root),
            Last = filename:join(Tree, "last"),
            Key = {Files, maps:with([args, cwd, env, mix, app_path], What), Links,
                   application:get_key(beam_com, vsn), os:getenv("BEAM_COM_CC")},
            case last(Last, Key) of
                {ok, Libs} ->
                    {ok, Libs, none};
                none ->
                    Make = fun(Long) ->
                                   new_make(What#{root := Root}, Arch, Links, Files, Tree, Long)
                           end,
                    case long(Make(false), Make) of
                        {0, Libs, _, Notes} ->
                            ok = file:write_file(Last, term_to_binary({Key, Libs})),
                            {ok, Libs, note(Notes)};
                        {_, [_ | _] = Libs, Text, _} ->
                            {ok, Libs, Text};
                        {_, [], Text, _} ->
                            {error, Text}
                    end
            end
    end.

%% The C code is for a long of 64 bits (beam_com_cc:is_long/1): the result of
%% a second run, which gives it one, when that run is as good as the first.
long({Status, Libs, _, Notes} = Result, Make) ->
    case beam_com_cc:is_long(Notes) andalso Make("64") of
        {Status64, [_ | _] = Libs64, _, _} = Result64 when Status64 =:= 0; Status =/= 0 ->
            case [Name || {Name, _} <- Libs, not lists:keymember(Name, 1, Libs64)] of
                [] -> Result64;
                _ -> Result
            end;
        _ ->
            Result
    end.

%% The libraries of the last run that worked, when it had the same Key.
last(File, Key) ->
    try
        {ok, Bin} = file:read_file(File),
        {Key, Libs} = binary_to_term(Bin),
        {ok, Libs}
    catch
        error:_ -> none
    end.

%% make/7 in a new copy. make runs again when the build calls c++, and the
%% C++ compiler is not in the cache: beam_com_cxx gets it. The same for C
%% code that needs clang (beam_com_cc:needs_clang/1).
new_make(What, Arch, Links, Files, Tree, Long) ->
    Cxx = beam_com_cxx:env(),
    {Status, _, Text, Notes} = Result = new_make(What, Arch, Links, Files, Tree, Long, Cxx),
    NeedsCxx = Cxx =:= [] andalso binary:match(Notes, <<"needs the C++ compiler">>) =/= nomatch,
    NeedsClang = Status =/= 0 andalso Arch =/= "wasm32" andalso beam_com_cc:needs_clang(Text),
    case (NeedsCxx orelse NeedsClang) andalso beam_com_cxx:get() of
        false ->
            Result;
        {ok, Env} ->
            new_make(What, Arch, Links, Files, Tree, Long,
                     [{"BEAM_COM_CC", "clang"} || NeedsClang] ++ Env);
        {error, Why} ->
            {1, [], unicode:characters_to_binary([[Text, ": "] || NeedsClang] ++ Why), Notes}
    end.

new_make(What, Arch, Links, Files, Tree, Long, Cxx) ->
    _ = file:del_dir_r(Tree),
    ok = filelib:ensure_path(Tree),
    Work = work_dir(Tree),
    try make(What, Arch, Links, Files, Work, Long, Cxx)
    after
        Work =:= Tree orelse file:del_dir_r(Work)
    end.

%% The run in the directory Work: {Status, Libraries, Text, Notes}. Status 0:
%% it worked, else Text is the error. Notes: what the compiler says about the
%% edge, or that the build needs the C++ compiler. Long: "64" for a long of
%% 64 bits at the edge, or false. Cxx: the variables of beam_com_cxx.
make(#{root := Root} = What, Arch, Links, Files, Work, Long, Cxx) ->
    Src = filename:join(Work, maps:get(name, What, filename:basename(Root))),
    %% The build path of Mix, with the application in lib/NAME.
    Build = filename:join(Work, "mix_build"),
    App = filename:join([Build, "lib", filename:basename(Src)]),
    Cwd = filename:absname(maps:get(cwd, What, Root), Root),
    Paths = paths(maps:get(app_path, What, ""), App, Build) ++ [{Root, Src}],
    %% The compiler writes what does not work at the edge into this file
    %% too: a task of Mix can hide the output of make.
    Notes = filename:join(Work, "notes"),
    Env = [{"BEAM_COM_CC_NOTES", Notes}, {"BEAM_COM_CC_LONG", Long}] ++ Cxx
        ++ env(Arch, Links, App, [{N, replace(V, Paths)} || {N, V} <- maps:get(env, What, [])]),
    ok = filelib:ensure_path(filename:join(App, "priv")),
    ok = copy(Files, Root, Src),
    {Status, Text} =
        case What of
            #{mix := Tasks} ->
                run(beam_com_build:executable(), ["mix", "do" | lists:join("+", Tasks)],
                    lists:keystore("MAKEFLAGS", 1, Env, {"MAKEFLAGS", make_flags(shell(Links))}), Src);
            _ ->
                Args = [replace(A, Paths) || A <- maps:get(args, What, [])],
                run(filename:join(Links, "make"), ["-k", "--debug=j"] ++ shell(Links) ++ Args, Env,
                    replace(Cwd, Paths))
        end,
    Status =:= 0 orelse binary:match(Text, <<"the C++ compiler is not there">>) =/= nomatch orelse
        io:format(standard_error, "DBG make ~p status ~p~n~ts~nDBG end~n", [Src, Status, Text]),
    Lines = case file:read_file(Notes) of
                {ok, Bin} -> Bin;
                {error, enoent} -> <<>>
            end,
    case libraries([filename:join(Src, "priv"), filename:join(App, "priv")], Arch) of
        [] when Status =:= 0, not is_map_key(mix, What) ->
            {1, [], ["make made no NIF library in priv/", last_line(Text)], Lines};
        Libs ->
            %% No library with the status 0: the compiler of mix.exs makes
            %% something else.
            {Status, Libs, message(Text), Lines}
    end.

%% The directory for make: Tree, or a new directory for temporary files
%% when make cannot read the path of Tree. It splits a path at a space,
%% and it has no quotes for a target. On Windows, the path of the user can
%% have a space (C:\Users\First Last): then a directory of all users.
work_dir(Tree) ->
    Name = "beam_com_cc_" ++ string:lowercase(binary_to_list(binary:encode_hex(rand:bytes(12)))),
    Bases = [D || V <- ["TMPDIR", "TMP", "TEMP"], D <- [os:getenv(V)], D =/= false, D =/= ""]
        ++ ["/tmp"] ++ [D || D <- [os:getenv("PROGRAMDATA")], D =/= false],
    Dirs = [Dir || not is_plain(Tree), Base <- Bases, Dir <- [filename:join(Base, Name)],
                   is_plain(Dir)],
    make_first(Dirs, Tree).

make_first([], Tree) -> Tree;
make_first([Dir | Dirs], Tree) ->
    case file:make_dir(Dir) of
        ok -> Dir;
        {error, _} -> make_first(Dirs, Tree)
    end.

%% No character of Path has a meaning in a Makefile or in a shell.
is_plain(Path) ->
    re:run(Path, "[\\s#$%:;=&|<>()\\[\\]{}*?!'\"`\\\\]", [unicode, {capture, none}]) =:= nomatch.

%% The paths of the caller for replace/2: its MIX_APP_PATH, and its build
%% path when MIX_APP_PATH is BUILD/lib/NAME.
paths("", _App, _Build) ->
    [];
paths(AppPath, App, Build) ->
    Lib = filename:dirname(AppPath),
    [{AppPath, App} | [{filename:dirname(Lib), Build} || filename:basename(Lib) =:= "lib"]].

%% --- the tools ----------------------------------------------------------------

%% The directory with the names of the tools, which this beam.com makes in
%% its cache (cc_links() of c_src/cosmo/beam_com.c).
links() ->
    case run("/zip/bin/cc_links", [], [], ".") of
        %% The last line: with BEAM_COM_VERBOSE=1, more lines come first.
        {0, Out} -> {ok, lists:last(string:lexemes(unicode:characters_to_list(Out), "\r\n"))};
        {_, Out} -> {error, string:trim(Out)}
    end.

%% The argument for the shell of the recipes, when the directory has one:
%% make does not take it from the environment. make reads the value as the
%% start of a command, so a space in the path has a \ before it.
shell(Links) ->
    Shell = filename:join(Links, "sh"),
    ["SHELL=" ++ escape(Shell) || filelib:is_regular(Shell)].

%% The arguments of shell/1 as MAKEFLAGS, for a make that a task of Mix
%% starts: false (no variable), or the argument as a word, which make
%% expands one time more.
make_flags([]) -> false;
make_flags([Arg]) -> escape(Arg).

%% A \ before a space and a \, and $$ for $.
escape(Text) ->
    Words = re:replace(Text, "[\\s\\\\]", "\\\\&", [global, unicode, {return, list}]),
    re:replace(Words, "[$]", "$$", [global, unicode, {return, list}]).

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
               {"MIX_BUILD_PATH", filename:dirname(filename:dirname(App))},
               {"MIX_COMPILE_PATH", filename:join(App, "ebin")},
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

%% The directories and the files of Root that the copy gets, a directory
%% before its files: [{Path, directory | {Size, Mode, Time}}].
files(Root) ->
    files(Root, "").

%% Dir is "" or "DIR/": filename:join/2 makes an absolute path of "".
files(Root, Dir) ->
    {ok, Names} = file:list_dir(filename:join(Root, Dir)),
    lists:append([file(Root, Name, Dir ++ Name) || Name <- lists:sort(Names)]).

file(Root, Name, Path) ->
    case file:read_file_info(filename:join(Root, Path), [{time, posix}]) of
        {ok, #file_info{type = directory}} ->
            case lists:member(Name, ?SKIP_DIRS) of
                true -> [];
                false -> [{Path, directory} | files(Root, Path ++ "/")]
            end;
        {ok, #file_info{type = regular, size = Size, mode = Mode, mtime = Time}} ->
            [{Path, {Size, Mode, Time}} || not lists:member(filename:extension(Name), ?SKIP_SUFFIXES)];
        _ ->
            %% A link to nothing, or a socket.
            []
    end.

%% To gets the files of files/1, with their times and modes.
copy(Files, From, To) ->
    ok = filelib:ensure_path(To),
    lists:foreach(
      fun({Path, directory}) ->
              ok = file:make_dir(filename:join(To, Path));
         ({Path, {_, Mode, Time}}) ->
              New = filename:join(To, Path),
              {ok, _} = file:copy(filename:join(From, Path), New),
              %% The owner can write the copy: a Makefile can change it.
              ok = file:write_file_info(New, #file_info{mode = Mode bor 8#600, mtime = Time,
                                                        atime = Time}, [{time, posix}])
      end, Files).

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

%% What does not work at the edge in the C code (beam_com_cc:note/1), or none.
note(Lines) ->
    case beam_com_cc:note(Lines) of
        none -> none;
        Note -> ["the C code ", Note]
    end.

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
