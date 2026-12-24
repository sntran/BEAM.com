%% The C++ compiler for the C++ code of a NIF (docs/NIFS.md, "C++ code"):
%% clang with libc++. It is large, and most projects do not need it, so
%% beam.com does not have it. The first C++ code gets it, and C code that
%% TinyCC cannot compile (beam_com_cc:needs_clang/1): one file of about 20 MB
%% for the CPU of the computer (scripts/cxx.sh). It stays in the cache, and
%% compiles for both CPUs.
%%
%% priv/cc/cxx.term has the URL, the size and the SHA-256 of the file
%% (scripts/cxx_pins.sh), so each beam.com takes only the file that it was
%% tested with. BEAM_COM_CXX=FILE takes a file of the disk in place of the
%% download, for a computer with no network. The SHA-256 must be the same.
%% BEAM_COM_CXX=0 turns the download off.
%%
%% The tools c++ and cc of c_src/cosmo/beam_com_cc.c run the compiler. They
%% get its place from the variables of env/0.
-module(beam_com_cxx).

-export([env/0, get/0, failed/0]).

-ifdef(TEST).
-export([get/2, unpack/2, cpu/2]).
-endif.

%% A connection of 0.5 Mbit/s needs about 5 minutes.
-define(TIMEOUT, 1200000).
-define(IDLE, 60000).

%% The variables for the tools when the compiler is in the cache, else [].
env() ->
    case pin() of
        #{} = Pin ->
            Dir = dir(Pin),
            case filelib:is_regular(clang(Dir)) of
                true -> variables(Dir);
                false -> []
            end;
        none ->
            []
    end.

%% {ok, Variables}, with a download when the compiler is not in the cache,
%% or {error, Text}.
get() ->
    case pin() of
        none -> {error, "it needs clang, and this beam.com does not know where to get it"};
        Pin -> beam_com_mix:with_code_path(fun() -> get(Pin, os:getenv("BEAM_COM_CXX")) end)
    end.

%% True after a get/0 that did not get the file, for example with no
%% network: the next beam.com can get it. So a build with no C++ code must
%% not stay as the result (beam_com_build:missing_nif/1).
failed() ->
    persistent_term:get({?MODULE, failed}, false).

%% The same for the file Pin and the value of BEAM_COM_CXX (false: not set).
%% The builds of the two CPUs run at the same time: one of them gets it.
get(Pin, From) ->
    Result = global:trans({?MODULE, self()}, fun() -> get_one(Pin, From) end, [node()]),
    element(1, Result) =:= error andalso From =/= "0" andalso
        persistent_term:put({?MODULE, failed}, true),
    Result.

get_one(#{name := Name} = Pin, From) ->
    Dir = dir(Pin),
    case filelib:is_regular(clang(Dir)) of
        true ->
            {ok, variables(Dir)};
        false when From =:= "0" ->
            {error, "it needs clang, the C++ compiler, and BEAM_COM_CXX=0 turns it off"};
        false ->
            try
                unpack(check(file(Pin, From), Pin), Dir),
                {ok, variables(Dir)}
            catch
                throw:{error, Format, Args} ->
                    {error, io_lib:format("it needs clang, the C++ compiler, and beam.com did not get it (" ++
                                              Format ++ "). You can get the file ~ts on another "
                                              "computer: BEAM_COM_CXX=FILE gives it to beam.com",
                                          Args ++ [url(Pin)])};
                error:{badmatch, {error, Why}} ->
                    {error, io_lib:format("it needs clang, the C++ compiler, and beam.com cannot write "
                                          "~ts into ~ts: ~tp", [Name, Dir, Why])}
            end
    end.

file(#{size := Size} = Pin, From) when From =:= false; From =:= "" ->
    io:format(standard_error, "~ts: the code of a NIF needs clang, the C++ compiler. Getting it one time "
              "(~b MB): ~ts~n", [beam_com_make:name(), (Size + 500000) div 1000000, url(Pin)]),
    beam_com_hex:http(get, url(Pin), [], none, Size, #{timeout => ?TIMEOUT, idle => ?IDLE});
file(_Pin, From) ->
    case file:read_file(From) of
        {ok, Data} -> Data;
        {error, Why} -> throw({error, "BEAM_COM_CXX: ~ts: ~ts", [From, file:format_error(Why)]})
    end.

check(Data, #{sha256 := Sum}) ->
    case string:lowercase(binary_to_list(binary:encode_hex(crypto:hash(sha256, Data)))) of
        Sum -> Data;
        Other -> throw({error, "the file has the SHA-256 ~ts, not ~ts", [Other, Sum]})
    end.

url(#{url := Url, name := Name}) -> Url ++ Name.

%% The file for this computer: #{url, name, size, sha256}, or none.
pin() ->
    case [Terms || D <- cc_dirs(), {ok, Terms} <- [file:consult(filename:join(D, "cxx.term"))]] of
        [Terms | _] ->
            {url, Url} = lists:keyfind(url, 1, Terms),
            Cpu = cpu(os:type(), erlang:system_info(system_architecture)),
            case lists:keyfind(Cpu, 2, Terms) of
                {file, Cpu, Name, Size, Sum} -> #{url => Url, name => Name, size => Size, sha256 => Sum};
                false -> none
            end;
        [] ->
            none
    end.

%% The folder of the compilers: of this beam_com, else of the zip (the unit
%% tests run another copy of this application).
cc_dirs() ->
    [filename:join(D, "cc") || D <- [persistent_term:get({beam_com_mix, priv}, beam_com_make:priv()),
                                     "/zip/lib/beam_com/priv"]].

%% clang is a program of the usual cosmocc, which runs on Windows as a
%% program for x86_64, also on a computer with ARM64.
cpu({_, windows}, _) -> "x86_64";
cpu(_, Architecture) -> hd(string:split(Architecture, "-")).

%% The folder has a part of the SHA-256 in its name: another beam.com can
%% need another file.
dir(#{sha256 := Sum}) ->
    filename:join(beam_com:cache_dir(), "cxx-" ++ lists:sublist(Sum, 16)).

clang(Dir) -> filename:join([Dir, "bin", "clang.com"]).

variables(Dir) ->
    [{"BEAM_COM_CXX_DIR", Dir}, {"BEAM_COM_CXX_ERL", erl_include()}].

%% The headers of a NIF as files of the disk: clang is another program, so
%% it does not see the zip of beam.com.
erl_include() ->
    [Src | _] = [I || D <- cc_dirs(), I <- [filename:join(D, "include")], filelib:is_dir(I)],
    Dir = filename:join(beam_com:cache_dir(), "erl-include-" ++ erlang:system_info(version)),
    ok = filelib:ensure_path(Dir),
    [begin
         {ok, New} = file:read_file(File),
         To = filename:join(Dir, filename:basename(File)),
         case file:read_file(To) of
             {ok, New} -> ok;
             _ -> ok = write(To, New)
         end
     end || File <- filelib:wildcard(filename:join(Src, "*.h"))],
    Dir.

%% The write is one step for a build that reads the file at the same time.
write(File, Data) ->
    Tmp = File ++ "." ++ os:getpid(),
    ok = file:write_file(Tmp, Data),
    file:rename(Tmp, File).

%% The files of Data, a tar.zst, in the folder Dir. It gets its name when it
%% has all of them. Another beam.com can make it at the same time: then that
%% one stays.
unpack(Data, Dir) ->
    Tar = iolist_to_binary(zstd:decompress(Data, #{windowLogMax => 27})),
    {ok, Files} = erl_tar:extract({binary, Tar}, [memory]),
    ok = filelib:ensure_dir(Dir),
    Tmp = beam_com_build:new_dir(filename:dirname(Dir), "cxx_"),
    try
        [begin
             File = filename:join(Tmp, Name),
             ok = filelib:ensure_dir(File),
             ok = write_sparse(File, Bin),
             filename:extension(Name) =:= ".com" andalso file:change_mode(File, 8#755)
         end || {Name, Bin} <- Files],
        case file:rename(Tmp, Dir) of
            ok -> ok;
            {error, _} = E -> true = filelib:is_regular(clang(Dir)) orelse E, ok
        end
    after
        file:del_dir_r(Tmp)
    end.

%% clang for aarch64 has 60 MB of zeros (scripts/ape_half.py): they become a
%% hole of the file, which needs no space on the disk.
write_sparse(File, Bin) ->
    {ok, Fd} = file:open(File, [write, raw, binary]),
    try
        ok = blocks(Fd, 0, Bin),
        {ok, _} = file:position(Fd, byte_size(Bin)),
        file:truncate(Fd)
    after
        file:close(Fd)
    end.

-define(BLOCK, 65536).

blocks(_Fd, _At, <<>>) ->
    ok;
blocks(Fd, At, <<0:?BLOCK/unit:8, Rest/binary>>) ->
    blocks(Fd, At + ?BLOCK, Rest);
blocks(Fd, At, Bin) ->
    Size = min(byte_size(Bin), ?BLOCK),
    <<Block:Size/binary, Rest/binary>> = Bin,
    ok = file:pwrite(Fd, At, Block),
    blocks(Fd, At + Size, Rest).
