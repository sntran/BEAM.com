%% The names of new files and directories (docs/UPSTREAM.md, C89). A path
%% that ends with ".." or "." exists, so file:make_dir/1 gives eexist:
%% File.mkdir_p/1 of Elixir needs it. On Unix, a name with a newline or a
%% tab, or with a dot or a space at its end, is a name as each other one.
%% The target of a link counts from the directory of the link: on Windows,
%% a link to a directory is another kind of link (C54). /tmp is a directory for temporary files on each system, also on Windows
%% (C90).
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
        [ok = name(Dir, N) || {unix, _} <- [os:type()], N <- ["new\nline", "tab\tx", "dot.", "space "]],
        ok = file:make_dir(filename:join(Dir, "lib")),
        ok = dir_link(filename:join(Dir, "lib/b"), "../b"),
        Tmp = "/tmp/file_names_check.tmp." ++ os:getpid(),
        ok = file:write_file(Tmp, "x"),
        ok = file:delete(Tmp),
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

%% Windows can refuse a link, when the user has no right to make one.
dir_link(Link, Target) ->
    case {file:make_symlink(Target, Link), os:type()} of
        {ok, _} ->
            {ok, Target} = file:read_link(Link),
            {ok, []} = file:list_dir(Link),
            ok;
        {{error, _}, {win32, _}} -> ok;
        {{error, _} = Error, _} -> Error
    end.

tmp() ->
    case [D || V <- ["TMPDIR", "TEMP"], D <- [os:getenv(V)], D =/= false, D =/= ""] of
        [D | _] -> D;
        [] -> "/tmp"
    end.
