-module(point_nif).
-export([new/2, length/1, info/0, only_native/0]).
-nifs([new/2, length/1, info/0, only_native/0]).
-on_load(init/0).

init() ->
    erlang:load_nif(filename:join(code:priv_dir(c_src_check), "point_nif"), 0).

new(_X, _Y) -> erlang:nif_error(not_loaded).
length(_Point) -> erlang:nif_error(not_loaded).
info() -> erlang:nif_error(not_loaded).
only_native() -> erlang:nif_error(not_loaded).
