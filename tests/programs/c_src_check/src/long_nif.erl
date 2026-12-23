%% C code for a long of 64 bits (c_src/long_nif.c).
-module(long_nif).
-export([run/2]).
-on_load(init/0).

init() -> erlang:load_nif(filename:join(code:priv_dir(c_src_check), "long_nif"), 0).

run(_Long, _UnsignedLong) -> erlang:nif_error(not_loaded).
