%% The list of the names of a directory (C80 of docs/UPSTREAM.md). On
%% FreeBSD with ZFS, readdir() of the libc stopped the VM for a directory
%% whose offsets are large, such as /etc/ssl/certs.
%%
%%   beam.com tests/programs/list_dir_check.erl -- DIR
%%
%% 1. The directories of the certificates of the systems, when they are
%%    there.
%% 2. A new directory in DIR with 3000 files: each name is there one time.
%%
%% Each line ends with "ok", and the last line is "list_dir_check: ok".
-module(list_dir_check).
-export([main/1]).

main([Dir]) ->
    [begin
         {ok, L} = file:list_dir(D),
         io:format("list_dir_check: ~ts, ~b names: ok~n", [D, length(L)])
     end || D <- ["/etc/ssl/certs", "/usr/share/certs/trusted", "/etc/openssl/certs",
                  "/usr/lib", "/usr/bin"],
            filelib:is_dir(D)],
    D = filename:join(Dir, "list_dir_check.tmp"),
    _ = file:del_dir_r(D),
    ok = file:make_dir(D),
    Names = lists:sort(["a-file-with-a-long-name-" ++ integer_to_list(I)
                        || I <- lists:seq(1, 3000)]),
    [ok = file:write_file(filename:join(D, N), <<>>) || N <- Names],
    {ok, Found} = file:list_dir(D),
    Names = lists:sort(Found),
    ok = file:del_dir_r(D),
    io:format("list_dir_check: 3000 new files: ok~n"),
    io:format("list_dir_check: ok~n").
