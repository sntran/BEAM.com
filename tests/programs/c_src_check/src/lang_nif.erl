%% The C language, for the compilers of beam.com (c_src/lang_nif.c).
-module(lang_nif).
-export([run/1]).
-on_load(init/0).

init() -> erlang:load_nif(filename:join(code:priv_dir(c_src_check), "lang_nif"), 0).

run(_Group) -> erlang:nif_error(not_loaded).
