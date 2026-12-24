%% The C library, as C code of a NIF sees it (c_src/iso_nif.c).
-module(iso_nif).
-export([run/0]).
-on_load(init/0).

init() -> erlang:load_nif(filename:join(code:priv_dir(c_src_check), "iso_nif"), 0).

run() -> erlang:nif_error(not_loaded).
