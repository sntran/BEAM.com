%% A precompiled NIF of C from Hex (docs/NIFS.md, "Precompiled NIF
%% libraries of Linux" and "Precompiled NIF libraries of macOS"): the NIF
%% of exqlite 0.44.0 (SQLite), as elixir_make gets it. OS linux: the
%% shared object of glibc for the CPU, on x86_64 on each system and on
%% aarch64 on Linux and Windows. OS darwin: the dylib of macOS for the
%% CPU, on macOS.
%%
%%   beam.com tests/programs/exqlite_check.erl -- linux|darwin DIR
%%
%% When DIR has no sqlite3_nif.so, the program gets the file of the
%% release of exqlite and checks its SHA-256 (the checksum file of the
%% package on Hex). beam.com can link exqlite as a static NIF, which
%% load_nif/2 finds first: so the program loads a copy of the file with
%% the module Elixir.Exqlite.Sqlite3NIX (one letter changed). It makes
%% that module with the functions of the NIF, as the Elixir code of the
%% package does, and calls them: a database in memory, statements with bindings, a
%% database in a file with two connections and a lock, the WAL mode (a
%% shared mapping and locks), serialize and deserialize, 50 processes at
%% a time, and an error.
%%
%% Each line ends with "ok" (or "skip" on a system that cannot run the
%% library), and the last line is "exqlite_check: ok".
-module(exqlite_check).
-export([main/1]).

-define(BASE, "https://github.com/elixir-sqlite/exqlite/releases/download/v0.44.0/").
-define(TARBALL(Target), "exqlite-nif-2.17-" ++ Target ++ "-0.44.0.tar.gz").
-define(M, 'Elixir.Exqlite.Sqlite3NIX').
%% SQLITE_OPEN_READWRITE bor SQLITE_OPEN_CREATE.
-define(RW, 6).

%% The checksums of checksum.exs of exqlite 0.44.0.
sha256("x86_64-linux-gnu") -> "cb3e478c62b25449157000f7dedd60db41c1319171f459e30267f0c021502e4e";
sha256("aarch64-linux-gnu") -> "f19a14b1eb43669a141645670d22cff8b0fd7880ffbd9c2ed86aae71173a75d6";
sha256("aarch64-apple-darwin") -> "f5bca24e8dd3b3b3fd04606df56a478d8ad6821b90e74b02701d673a37a0a1f7";
sha256("x86_64-apple-darwin") -> "3f706df01f8f1b642f8f9237f4aadbac2f3287b1de02dc1267754e86f396c579".

%% The NIF functions of Exqlite.Sqlite3NIF 0.44.0.
funcs() ->
    [{open, 2}, {close, 1}, {execute, 2}, {changes, 1}, {prepare, 2}, {reset, 1},
     {bind_parameter_count, 1}, {bind_parameter_index, 2}, {bind_text, 3}, {bind_blob, 3},
     {bind_integer, 3}, {bind_float, 3}, {bind_null, 2}, {step, 2}, {multi_step, 3},
     {columns, 2}, {last_insert_rowid, 1}, {transaction_status, 1}, {serialize, 2},
     {deserialize, 3}, {release, 2}, {enable_load_extension, 2}, {set_update_hook, 2},
     {set_authorizer, 2}, {set_log_hook, 1}, {interrupt, 1}, {set_busy_timeout, 2},
     {set_progress_handler_steps, 2}, {cancel, 1}, {errmsg, 1}, {errstr, 1},
     {erlang_allocator_enabled, 0}].

main([Os, Dir]) when Os =:= "linux"; Os =:= "darwin" ->
    Cpu = case erlang:system_info(system_architecture) of
              "x86_64" ++ _ -> "x86_64";
              "aarch64" ++ _ -> "aarch64";
              Other -> Other
          end,
    case target(Os, Cpu, os:type()) of
        {ok, Target} ->
            run(Target, Dir);
        {skip, Why} ->
            io:format("exqlite_check: ~s: ~s: skip~n", [Os, Why]),
            io:format("exqlite_check: ok~n")
    end.

target("linux", "x86_64", _) -> {ok, "x86_64-linux-gnu"};
target("linux", "aarch64", {unix, linux}) -> {ok, "aarch64-linux-gnu"};
target("linux", "aarch64", {unix, windows}) -> {ok, "aarch64-linux-gnu"};
target("linux", _, _) -> {skip, "the code of aarch64 for Linux runs only on Linux and Windows"};
target("darwin", Cpu, {unix, darwin}) -> {ok, Cpu ++ "-apple-darwin"};
target("darwin", _, _) -> {skip, "the dylib of macOS runs only on macOS"}.

run(Target, Dir) ->
    Lib = filename:join(Dir, "sqlite3_nif.so"),
    case filelib:is_regular(Lib) of
        true -> ok;
        false -> fetch(Target, Lib)
    end,
    {ok, Bytes} = file:read_file(Lib),
    Copy = filename:join(filename:dirname(Lib), "sqlite3_nix.so"),
    ok = file:write_file(Copy, binary:replace(Bytes, <<"Elixir.Exqlite.Sqlite3NIF">>,
                                              <<"Elixir.Exqlite.Sqlite3NIX">>, [global])),
    T0 = erlang:monotonic_time(millisecond),
    {module, ?M} = code:load_binary(?M, "sqlite3_nix.erl", module(filename:rootname(Copy))),
    check("compile and load in ~b ms", [erlang:monotonic_time(millisecond) - T0], true),
    memory_db(),
    File = db_path(filename:join(Dir, "check.db")),
    file_db(File),
    wal_db(db_path(filename:join(wal_dir(Dir), "wal.db"))),
    many(File),
    {ok, Db} = ?M:open(<<":memory:">>, ?RW),
    Error = ?M:prepare(Db, <<"selec 1">>),
    ok = ?M:close(Db),
    check("an error gives its message", [],
          case Error of
              {error, Msg} -> is_binary(Msg) andalso binary:match(Msg, <<"syntax error">>) =/= nomatch;
              _ -> false
          end),
    io:format("exqlite_check: ok~n").

%% A database in memory: 1000 rows with bindings in one transaction, an
%% aggregate, the rows in chunks, and a copy by serialize and deserialize.
memory_db() ->
    {ok, Db} = ?M:open(<<":memory:">>, ?RW),
    ok = ?M:execute(Db, <<"create table t (id integer primary key, name text, v real)">>),
    ok = ?M:execute(Db, <<"begin">>),
    {ok, Ins} = ?M:prepare(Db, <<"insert into t (name, v) values (?1, ?2)">>),
    [begin
         0 = ?M:bind_text(Ins, 1, <<"name", (integer_to_binary(I))/binary>>),
         0 = ?M:bind_float(Ins, 2, I / 2),
         done = ?M:step(Db, Ins),
         ok = ?M:reset(Ins)
     end || I <- lists:seq(1, 1000)],
    ok = ?M:execute(Db, <<"commit">>),
    ok = ?M:release(Db, Ins),
    {ok, Sel} = ?M:prepare(Db, <<"select count(*), sum(v), max(id) from t">>),
    Row = ?M:step(Db, Sel),
    check("1000 rows with bindings, and an aggregate", [], Row =:= {row, [1000, 250250.0, 1000]}),
    {ok, All} = ?M:prepare(Db, <<"select id, name from t order by id">>),
    Rows = chunks(Db, All, []),
    check("the rows in chunks of 100", [],
          length(Rows) =:= 1000 andalso hd(Rows) =:= [1, <<"name1">>]
          andalso lists:last(Rows) =:= [1000, <<"name1000">>]),
    {ok, Bin} = ?M:serialize(Db, <<"main">>),
    {ok, Copy} = ?M:open(<<":memory:">>, ?RW),
    ok = ?M:deserialize(Copy, <<"main">>, Bin),
    {ok, Count} = ?M:prepare(Copy, <<"select count(*) from t">>),
    check("serialize and deserialize ~b bytes", [byte_size(Bin)], ?M:step(Copy, Count) =:= {row, [1000]}),
    ok = ?M:close(Copy),
    ok = ?M:close(Db).

%% Each chunk has its rows in the reverse order, as Exqlite.Sqlite3 reads it.
chunks(Db, Stmt, Acc) ->
    case ?M:multi_step(Db, Stmt, 100) of
        {rows, Rows} -> chunks(Db, Stmt, [lists:reverse(Rows) | Acc]);
        {done, Rows} -> lists:append(lists:reverse([lists:reverse(Rows) | Acc]))
    end.

%% A database in a file with two connections: an exclusive transaction
%% of one connection locks the other one out.
file_db(File) ->
    _ = file:delete(File),
    {ok, A} = ?M:open(unicode:characters_to_binary(File), ?RW),
    ok = ?M:execute(A, <<"create table k (x integer)">>),
    {ok, B} = ?M:open(unicode:characters_to_binary(File), ?RW),
    ok = ?M:set_busy_timeout(B, 0),
    ok = ?M:execute(A, <<"begin exclusive">>),
    Locked = ?M:execute(B, <<"insert into k values (1)">>),
    ok = ?M:execute(A, <<"commit">>),
    Free = ?M:execute(B, <<"insert into k values (2)">>),
    {ok, S} = ?M:prepare(A, <<"select sum(x) from k">>),
    Sum = ?M:step(A, S),
    ok = ?M:close(B),
    ok = ?M:close(A),
    check("two connections of a file and its lock", [],
          element(1, Locked) =:= error andalso Free =:= ok andalso Sum =:= {row, [2]}).

%% The path of a database for SQLite. On Windows, its Unix VFS takes
%% "D:\a\b" as a relative path: the path of Cosmopolitan is "/D/a/b".
db_path([D, $: | Rest]) when (D >= $A andalso D =< $Z) orelse (D >= $a andalso D =< $z) ->
    [$/, D | [case C of $\\ -> $/; _ -> C end || C <- Rest]];
db_path(File) ->
    File.

%% The WAL needs a shared mapping of a file, which the shared folder of a
%% VM can refuse, as a network file system does (the documentation of
%% SQLite). The database of the WAL goes into a folder of the system.
wal_dir(Dir) ->
    Tmps = [T || T <- [os:getenv(V) || V <- ["TMPDIR", "TEMP", "TMP"]], T =/= false] ++ ["/tmp"],
    case [T || T <- Tmps, filelib:is_dir(T)] of
        [Tmp | _] ->
            Wal = filename:join(Tmp, "exqlite_check-" ++ os:getpid()),
            ok = filelib:ensure_path(Wal),
            Wal;
        [] ->
            Dir
    end.

%% The WAL mode: the index of the WAL is a shared mapping of a file, with
%% locks on it. A second connection reads the rows of the first.
wal_db(File) ->
    [_ = file:delete(F) || F <- [File, File ++ "-wal", File ++ "-shm"]],
    {ok, A} = ?M:open(unicode:characters_to_binary(File), ?RW),
    {ok, Mode} = ?M:prepare(A, <<"pragma journal_mode=wal">>),
    Wal = ?M:step(A, Mode),
    ok = ?M:release(A, Mode),
    ok = ?M:execute(A, <<"create table w (x integer)">>),
    ok = ?M:execute(A, <<"insert into w values (40), (2)">>),
    {ok, B} = ?M:open(unicode:characters_to_binary(File), ?RW),
    {ok, S} = ?M:prepare(B, <<"select sum(x) from w">>),
    Sum = ?M:step(B, S),
    ok = ?M:release(B, S),
    ok = ?M:close(B),
    ok = ?M:close(A),
    [_ = file:delete(F) || F <- [File, File ++ "-wal", File ++ "-shm"]],
    %% The folder of wal_dir/1 (not the folder of the files, which keeps its
    %% other files).
    _ = file:del_dir(filename:dirname(File)),
    check("the WAL mode", [], Wal =:= {row, [<<"wal">>]} andalso Sum =:= {row, [42]}).

%% 50 processes at a time, each with its own connection to the file.
many(File) ->
    Self = self(),
    Name = unicode:characters_to_binary(File),
    Pids = [spawn(fun() ->
                          {ok, Db} = ?M:open(Name, ?RW),
                          ok = ?M:set_busy_timeout(Db, 5000),
                          {ok, S} = ?M:prepare(Db, <<"select sum(x) from k">>),
                          R = ?M:step(Db, S),
                          ok = ?M:release(Db, S),
                          ok = ?M:close(Db),
                          Self ! {done, R}
                  end) || _ <- lists:seq(1, 50)],
    Rs = [receive {done, R} -> R after 120000 -> timeout end || _ <- Pids],
    check("50 processes at a time", [], lists:all(fun(R) -> R =:= {row, [2]} end, Rs)).

check(What, Args, true) ->
    io:format("exqlite_check: " ++ What ++ ": ok~n", Args);
check(What, Args, false) ->
    io:format("exqlite_check: " ++ What ++ ": failed~n", Args),
    halt(1).

fetch(Target, Lib) ->
    %% The calls by name put inets and ssl into the program of this script.
    _ = inets:start(),
    ok = ssl:start(),
    Ssl = [{verify, verify_peer}, {cacerts, public_key:cacerts_get()}, {depth, 5},
           {customize_hostname_check, [{match_fun, public_key:pkix_verify_hostname_match_fun(https)}]}],
    {ok, {{_, 200, _}, _, Tar}} =
        httpc:request(get, {?BASE ++ ?TARBALL(Target), []}, [{ssl, Ssl}, {timeout, 120000}],
                      [{body_format, binary}]),
    Sum = binary:encode_hex(crypto:hash(sha256, Tar), lowercase),
    check("the checksum of ~s", [?TARBALL(Target)], Sum =:= list_to_binary(sha256(Target))),
    %% The members have names such as "./sqlite3_nif.so".
    {ok, Files} = erl_tar:extract({binary, Tar}, [compressed, memory]),
    [So] = [Bin || {Name, Bin} <- Files, filename:basename(Name) =:= "sqlite3_nif.so"],
    ok = filelib:ensure_dir(Lib),
    ok = file:write_file(Lib, So).

%% The module of the NIF: a stub for each function, and the on_load of
%% the package.
module(Path) ->
    Mod = {attribute, 1, module, ?M},
    Exports = {attribute, 1, export, funcs()},
    OnLoad = {attribute, 1, on_load, {load_nif, 0}},
    Load = {function, 1, load_nif, 0,
            [{clause, 1, [], [],
              [{call, 1, {remote, 1, {atom, 1, erlang}, {atom, 1, load_nif}},
                [{string, 1, Path},
                 {map, 1, [{map_field_assoc, 1, {atom, 1, disable_erlang_allocator}, {atom, 1, false}}]}]}]}]},
    Stubs = [{function, 1, F, A,
              [{clause, 1, [{var, 1, '_'} || _ <- lists:seq(1, A)], [],
                [{call, 1, {remote, 1, {atom, 1, erlang}, {atom, 1, nif_error}}, [{atom, 1, not_loaded}]}]}]}
             || {F, A} <- funcs()],
    {ok, ?M, Bin} = compile:forms([Mod, Exports, OnLoad, Load | Stubs], [binary, return_errors]),
    Bin.
