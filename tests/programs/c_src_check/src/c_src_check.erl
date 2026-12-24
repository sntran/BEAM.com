%% C code that beam.com compiles itself (docs/NIFS.md, "C code of a
%% project"): c_src/ of this project, with no build file, and two packages
%% of Hex with port_specs (rebar.config).
%%
%%   beam.com tests/programs/c_src_check --main c_src_check
%%   beam.com tests/programs/c_src_check --main c_src_check -o c_src_check.com
%%
%% Each line ends with "ok", and the last line is "c_src_check: ok". The
%% edge part of the program has the same code in WebAssembly
%% (tests/host/boot_app_com.mjs runs it).
-module(c_src_check).
-export([main/1]).

main(_) ->
    P = point_nif:new(3.0, 4.0),
    check("a resource", 5.0 =:= point_nif:length(P)),
    [Cpu | Info] = string:split(point_nif:info(), " "),
    check("the C library on " ++ Cpu,
          Info =:= ["1 1.414 No such file or directory"]
          andalso (Cpu =:= "wasm32" orelse lists:prefix(Cpu, erlang:system_info(system_architecture)))),
    check("badarg", try point_nif:length(1) catch error:badarg -> true end),
    check("a function that the edge does not have",
          case Cpu of
              "wasm32" -> try point_nif:only_native() catch error:{wasm_trap, _} -> true end;
              _ -> 7 =:= point_nif:only_native()
          end),
    [check("the C language: " ++ Group, Number =:= lang_nif:run(N))
     || {N, Group, Number} <- [{0, "goto and switch", 1375055269}, {1, "numbers", 1707273696},
                               {2, "structures", 1101233164}, {3, "macros", 3370438207},
                               {4, "functions", 411237539},
                               {5, "builtin functions", 2273979450},
                               {6, "thread-local data", 384914735},
                               {7, "copies", 2945444918},
                               {8, "loops and small functions", 2874820489},
                               {9, "divisions and rotations", 1857356395}]],
    Wrong = iso_nif:run(),
    [io:format("c_src_check: wrong: ~p~n", [Wrong]) || Wrong =/= []],
    check("the functions of C", Wrong =:= []),
    %% -1443109011459 and 18446744073709551615 need 64 bits.
    check("a long of 64 bits", {8370998365875931619, -1443109011459, 18446744073709551615}
          =:= long_nif:run(16#7000000001, 18446744073709551614)),
    %% The WebAssembly in the native beam.com has no exceptions.
    [check("setjmp", [70, 0, -1, 603, 178, 102, 42, 1000] =:= jump_nif:run())
     || lists:prefix(Cpu, erlang:system_info(system_architecture))],
    Me = self(),
    [spawn_link(fun() -> [5.0 = point_nif:length(point_nif:new(3.0, 4.0)) || _ <- lists:seq(1, 2000)],
                         Me ! done end) || _ <- lists:seq(1, 50)],
    [receive done -> ok end || _ <- lists:seq(1, 50)],
    check("50 processes", true),
    Json = {[{<<"a">>, [1, 2.5, true, null, <<"S", 16#C6, 16#A1, "n">>]}, {<<"b">>, {[]}}]},
    Text = iolist_to_binary(jiffy:encode(Json)),
    check("jiffy: " ++ unicode:characters_to_list(Text), Json =:= jiffy:decode(Text)),
    Bytes = crypto:strong_rand_bytes(100000),
    check("b64fast", base64:encode(Bytes) =:= b64fast:encode64(Bytes)),
    io:format("c_src_check: ok~n").

check(Name, true) -> io:format("c_src_check: ~ts: ok~n", [Name]);
check(Name, _) -> io:format("c_src_check: ~ts: failed~n", [Name]), erlang:halt(1).
