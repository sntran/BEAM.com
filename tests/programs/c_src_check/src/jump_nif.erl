%% setjmp and longjmp, for the compilers of beam.com (c_src/jump_nif.c).
-module(jump_nif).
-export([run/0]).
-on_load(init/0).

init() -> erlang:load_nif(filename:join(code:priv_dir(c_src_check), "jump_nif"), 0).

run() -> erlang:nif_error(not_loaded).
