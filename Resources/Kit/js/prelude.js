// Mantle Kit for JavaScript/TypeScript: small conveniences written in JS on top of the host API.
// Runs once per script context, right after the generated API classes and services are set up,
// and before the entry script itself. It can only call the public API (World, Players, State,
// Net, UI, Entity, Signal, ...), so it can't widen what scripts are allowed to do.
// __mantleKitExtend is deleted from the global object right after this file finishes running.
//
// Reference copy for tooling (type generation, docs) -- the actual runtime never reads this
// file. MantleQuickJSPrelude.cpp embeds an identical copy directly, the same reason
// MantleLuau.cpp embeds its own Luau prelude: no filesystem read needed to execute it, Shipping
// or otherwise. Keep the two in sync by hand.

const extend = __mantleKitExtend;

// Signal.prototype.wait() -> Promise
// Resolves the next time the signal fires. Resolves with a single value when the signal fired
// with exactly one argument, otherwise with an array of every argument.
extend("Signal", "wait", function () {
	const self = this;
	return new Promise(function (resolve) {
		self.once(function (...args) {
			resolve(args.length <= 1 ? args[0] : args);
		});
	});
});

// State.observe(key, fn) -> Connection
// Calls fn(value) once immediately with the current value, then again every time it changes.
extend("State", "observe", function (key, fn) {
	if (typeof key !== "string") {
		throw new TypeError("State.observe: argument 1 (key) must be a string");
	}
	if (typeof fn !== "function") {
		throw new TypeError("State.observe: argument 2 (handler) must be a function");
	}
	const self = this;
	task.spawn(fn, self.get(key));
	return self.changed.connect(function (changedKey, value) {
		if (changedKey === key) {
			fn(value);
		}
	});
});

// Exports.get(package) -> an object whose members call that package's exports. Looked up at each call, so a
// held object keeps working across the package's reloads. Export names are exact, not camelCased.
function exportTable(pkg) {
	const cache = new Map();
	return new Proxy({}, {
		get(target, name) {
			if (typeof name !== "string") return undefined;
			// Names JavaScript itself probes for (a promise looks for then, JSON for toJSON, string joins for toString) stay
			// the object's own unless the package really published an export of that name.
			if ((name === "then" || name === "toJSON" || name === "toString" || name === "valueOf") && !Exports.has(pkg, name)) {
				return Reflect.get(target, name);
			}
			let fn = cache.get(name);
			if (!fn) {
				fn = (...args) => {
					const r = Exports.call(pkg, name, ...args);
					if (r === undefined) return undefined;
					if (r[0]) return r[1];
					throw new Error(r[1]);
				};
				cache.set(name, fn);
			}
			return fn;
		},
		set() {
			throw new TypeError("an export table is read-only; the package that owns it sets exports with Exports.set");
		},
	});
}
extend("Exports", "get", function (pkg) {
	if (typeof pkg !== "string") {
		throw new TypeError("Exports.get: argument 1 (package) must be a string");
	}
	return exportTable(pkg);
});
extend("Exports", "getPlace", function () {
	return exportTable("");
});

// Entity.prototype.observeAttribute(name, fn) -> Connection
// Calls fn(value) now and every time the named attribute changes.
extend("Entity", "observeAttribute", function (name, fn) {
	const self = this;
	task.spawn(fn, self.getAttribute(name));
	return self.attributeChanged.connect(function (changed, value) {
		if (changed === name) {
			fn(value);
		}
	});
});

// Player.prototype.observeAttribute(name, fn) -> Connection (1.113). The same as Entity's.
extend("Player", "observeAttribute", function (name, fn) {
	const self = this;
	task.spawn(fn, self.getAttribute(name));
	return self.attributeChanged.connect(function (changed, value) {
		if (changed === name) {
			fn(value);
		}
	});
});

// Remote.prototype.invokeServer(...args) / invokeClient(player, ...args) -> Promise (1.113). Resolves with the handler's
// answer (an array when it gave several) or rejects with an Error carrying its message.
function invokeAnswer(signal) {
	return new Promise(function (resolve, reject) {
		signal.once(function (r) {
			if (!r.ok) {
				reject(new Error(r.error));
				return;
			}
			const n = r.count || 0;
			const values = r.values || [];
			resolve(n === 0 ? undefined : n === 1 ? values[0] : values.slice(0, n));
		});
	});
}
extend("Remote", "invokeServer", function (...args) {
	try {
		return invokeAnswer(this.invokeServerAsync(...args));
	} catch (e) {
		return Promise.reject(e);
	}
});
extend("Remote", "invokeClient", function (player, ...args) {
	try {
		return invokeAnswer(this.invokeClientAsync(player, ...args));
	} catch (e) {
		return Promise.reject(e);
	}
});
// Remote.runInvoke(handler, token, ...args): the host runs an onServerInvoke/onClientInvoke handler through this and
// gets its answer back, after awaiting it when the handler is async or returns a promise.
extend("Remote", "runInvoke", function (fn, token, ...args) {
	const fail = function (e) {
		Net.invokeReply(token, false, e instanceof Error ? e.message : String(e));
	};
	let answer;
	try {
		answer = fn(...args);
	} catch (e) {
		fail(e);
		return;
	}
	if (answer !== null && typeof answer === "object" && typeof answer.then === "function") {
		answer.then(function (value) { Net.invokeReply(token, true, value); }, fail);
	} else {
		Net.invokeReply(token, true, answer);
	}
});
