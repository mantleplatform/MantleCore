# Mantle Kit for Python: small conveniences written in Python on top of the host API.
# Runs once per VM before any script, in its own module. It only calls the registry-generated
# API (Signal.connect/once, State.get, Entity.get_attribute/attribute_changed) plus the two
# builtins __mantle_extend and __mantle_signal_wait_token, so it can't widen what scripts are
# allowed to do -- exactly like Resources/Kit/luau/prelude.luau and Kit/js/prelude.js. Ported
# from ScriptLab's Resources/Kit/python/prelude.py (Lab* -> Mantle* throughout).
#
# Signal.wait() has no coroutine trick to write here (unlike the Luau Kit's
# coroutine.yield()-based Wait): PocketPy generators are driven by the host, not by the script,
# so `signal.wait()` just returns a token object; the *caller* suspends with `yield token`, and
# the host (MantlePocketPy.cpp's FVm::ResumeTask) fills in `token.result` with the signal's
# arguments before resuming. See MantlePocketPy.cpp's header comment for why `x = yield expr`
# (PocketPy's grammar only allows `yield expr` as a bare statement, not an expression) isn't the
# idiom here.


def _signal_wait(self):
    return __mantle_signal_wait_token(self)


__mantle_extend("Signal", "wait", _signal_wait)


def _state_observe(self, key, fn):
    if not isinstance(key, str):
        raise TypeError("State.observe: argument 1 (key) must be a string")
    if not callable(fn):
        raise TypeError("State.observe: argument 2 (handler) must be a function")
    task.spawn(fn, self.get(key))

    def _relay(changed_key, value):
        if changed_key == key:
            fn(value)

    return self.changed.connect(_relay)


__mantle_extend("State", "observe", _state_observe)


def _entity_observe_attribute(self, name, fn):
    if not isinstance(name, str):
        raise TypeError("Entity.observe_attribute: argument 1 (name) must be a string")
    if not callable(fn):
        raise TypeError("Entity.observe_attribute: argument 2 (handler) must be a function")
    task.spawn(fn, self.get_attribute(name))

    def _relay(changed_name, value):
        if changed_name == name:
            fn(value)

    return self.attribute_changed.connect(_relay)


__mantle_extend("Entity", "observe_attribute", _entity_observe_attribute)


def _player_observe_attribute(self, name, fn):
    if not isinstance(name, str):
        raise TypeError("Player.observe_attribute: argument 1 (name) must be a string")
    if not callable(fn):
        raise TypeError("Player.observe_attribute: argument 2 (handler) must be a function")
    task.spawn(fn, self.get_attribute(name))

    def _relay(changed_name, value):
        if changed_name == name:
            fn(value)

    return self.attribute_changed.connect(_relay)


__mantle_extend("Player", "observe_attribute", _player_observe_attribute)


def _export_function(package, name):
    def _call(*args):
        r = Exports.call(package, name, *args)
        if r is None:
            return None
        if r[0]:
            return r[1]
        raise RuntimeError(r[1])

    return _call


def _export_table(package):
    # The package lives in the closure, not on the object, so no export name can clash with it. An export whose name Python
    # resolves itself (a dunder) is reached as table["name"]. PocketPy does not call __setattr__, so unlike Luau and JS a write
    # to the table just sets an attribute on that one object; it never reaches the package's exports.
    class _ExportTable:
        def __getattr__(self, name):
            return _export_function(package, name)

        def __getitem__(self, name):
            return _export_function(package, name)

    return _ExportTable()


def _exports_get(self, package):
    if not isinstance(package, str):
        raise TypeError("Exports.get: argument 1 (package) must be a string")
    return _export_table(package)


__mantle_extend("Exports", "get", _exports_get)
__mantle_extend("Exports", "get_place", lambda self: _export_table(""))


# Remote.invoke_server(*args) / invoke_client(player, *args) (1.113): generators, so a script writes
# answer = yield from remote.invoke_server(...). The answer is the handler's value (a tuple when it gave several);
# a failure raises RuntimeError with its message.
def _invoke_answer(r):
    if not r["ok"]:
        raise RuntimeError(r["error"])
    n = r.get("count") or 0
    values = r.get("values") or []
    if n == 0:
        return None
    if n == 1:
        return values[0]
    return tuple(values[:n])


def _remote_invoke_server(self, *args):
    token = self.invoke_server_async(*args).wait()
    yield token
    return _invoke_answer(token.result[0])


def _remote_invoke_client(self, player, *args):
    token = self.invoke_client_async(player, *args).wait()
    yield token
    return _invoke_answer(token.result[0])


def _generator_sample():
    yield None


_GeneratorType = type(_generator_sample())


# Remote.run_invoke(handler, token, *args): the host runs an on_server_invoke/on_client_invoke handler through this and
# gets its answer back. A handler that waits is a generator; its return value is the answer.
def _remote_run_invoke(fn, token, *args):
    try:
        answer = fn(*args)
        if type(answer) is _GeneratorType:
            answer = yield from answer
    except Exception as e:
        Net.invoke_reply(token, False, str(e))
        return
    if type(answer) is tuple:
        Net.invoke_reply(token, True, *answer)
    else:
        Net.invoke_reply(token, True, answer)


__mantle_extend("Remote", "invoke_server", _remote_invoke_server)
__mantle_extend("Remote", "invoke_client", _remote_invoke_client)
__mantle_extend("Remote", "run_invoke", _remote_run_invoke)
