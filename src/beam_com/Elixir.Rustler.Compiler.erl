%% The module Rustler.Compiler of Elixir, for a package that calls
%% compile_crate/3 itself, and not through "use Rustler" (ex_ratatui, for
%% example). It gives the NIF of beam_com_rustler, and runs no cargo. The
%% package rustler, when a project has it, comes first in the code path
%% (beam_com_rustler:own_rustler/0).
-module('Elixir.Rustler.Compiler').

-export(['__info__'/1, compile_crate/3]).

'__info__'(module) -> ?MODULE;
'__info__'(functions) -> [{compile_crate, 3}];
'__info__'(macros) -> [];
'__info__'(attributes) -> [];
'__info__'(compile) -> [];
'__info__'(md5) -> undefined;
'__info__'(struct) -> nil;
'__info__'(exports_md5) -> undefined;
'__info__'(deprecated) -> [].

%% App: the application. Env: its config for the module. Opts: the options
%% of "use Rustler".
compile_crate(App, Env, Opts) ->
    beam_com_rustler:compile_crate(App, Env, Opts).
