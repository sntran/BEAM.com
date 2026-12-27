%% The names of new files and directories (docs/UPSTREAM.md, C89). A path
%% that ends with ".." or "." exists, so file:make_dir/1 gives eexist:
%% File.mkdir_p/1 of Elixir needs it. On Unix, a name with a newline or a
%% tab, or with a dot or a space at its end, is a name as each other one.
%% The target of a link counts from the directory of the link: on Windows,
%% a link to a directory is another kind of link (C54). /tmp is a directory
%% for temporary files on each system, also on Windows (C90). There, the
%% work directory and the path of the program have their drive (C97), and a
%% file that had a dot at the start of its name is not hidden, so a program
%% can write it again (C100).
%%   beam.com tests/programs/file_names_check.erl
-module(file_names_check).
-export([main/1]).

main(_) ->
    Dir = filename:join(tmp(), "file_names_check." ++ os:getpid()),
    ok = file:make_dir(Dir),
    try
        ok = file:make_dir(filename:join(Dir, "a")),
        [{error, eexist} = file:make_dir(Dir ++ P) || P <- ["/a/..", "/a/.", "/a/../a/../", "/a/"]],
        ok = file:make_dir(Dir ++ "/a/../b"),
        [ok = name(Dir, N) || not is_windows(), N <- ["new\nline", "tab\tx", "dot.", "space "]],
        ok = file:make_dir(filename:join(Dir, "lib")),
        ok = dir_link(filename:join(Dir, "lib/b"), "../b"),
        Tmp = "/tmp/file_names_check.tmp." ++ os:getpid(),
        ok = file:write_file(Tmp, "x"),
        ok = file:delete(Tmp),
        ok = file:set_cwd(Dir),
        {ok, Cwd} = file:get_cwd(),
        {ok, [[Exe]]} = init:get_argument(beam_com_exe),
        [match = re:run(P, "^/[A-Za-z]/", [{capture, none}]) || is_windows(), P <- [Cwd, Exe]],
        ok = dot_name(Dir),
        ok = file:set_cwd(tmp()),
        io:format("file_names_check: ok~n")
    after
        ok = file:del_dir_r(Dir)
    end.

%% A file, a second name for it, and a directory.
name(Dir, Name) ->
    File = filename:join(Dir, Name),
    To = filename:join([Dir, "a", Name]),
    ok = file:write_file(File, Name),
    ok = file:rename(File, To),
    {ok, <<_, _/binary>>} = file:read_file(To),
    {ok, [Name]} = file:list_dir(filename:join(Dir, "a")),
    ok = file:delete(To),
    ok = file:make_dir(File).

%% A file with a dot at the start of its name gets another name, and then a
%% new content. On Windows, also a file that is hidden gets a new content.
dot_name(Dir) ->
    Dot = filename:join(Dir, ".dot"),
    File = filename:join(Dir, "file"),
    ok = file:write_file(Dot, "one"),
    ok = file:write_file(Dot, "two"),
    ok = file:rename(Dot, File),
    ok = file:write_file(File, "three"),
    is_windows() andalso
        begin
            false = is_hidden(),
            <<>> = attrib(["+h", "file"]),
            ok = file:write_file(File, "four"),
            true = is_hidden()
        end,
    ok = file:delete(File).

%% attrib.exe writes the attributes before the path, for example
%% "A  H   C:\dir\file".
is_hidden() ->
    [Attributes | _] = binary:split(attrib(["file"]), <<":">>),
    nomatch =/= binary:match(binary:part(Attributes, 0, byte_size(Attributes) - 1), <<"H">>).

attrib(Args) ->
    Port = open_port({spawn_executable, os:find_executable("attrib")},
                     [binary, exit_status, {args, Args}]),
    attrib(Port, <<>>).

attrib(Port, Acc) ->
    receive
        {Port, {data, Data}} -> attrib(Port, <<Acc/binary, Data/binary>>);
        {Port, {exit_status, 0}} -> Acc
    after 60000 -> error(attrib)
    end.

%% Windows can refuse a link, when the user has no right to make one.
dir_link(Link, Target) ->
    case {file:make_symlink(Target, Link), is_windows()} of
        {ok, _} ->
            {ok, Target} = file:read_link(Link),
            {ok, []} = file:list_dir(Link),
            ok;
        {{error, _}, true} -> ok;
        {{error, _} = Error, _} -> Error
    end.

%% os:type/0 of beam.com is {unix, windows} there.
is_windows() -> element(2, os:type()) =:= windows.

tmp() ->
    case [D || V <- ["TMPDIR", "TEMP"], D <- [os:getenv(V)], D =/= false, D =/= ""] of
        [D | _] -> D;
        [] -> "/tmp"
    end.
