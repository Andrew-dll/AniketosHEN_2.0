R"JS(if (typeof globalThis === 'undefined')
  (function () { this.globalThis = this; })();
(function () {
  if (typeof globalThis.__aniketosDiag === 'function') return;
  globalThis.__aniketosDiag = function (component) {
    var seen = {};
    var diag = function (what, ok, detail) {
      var value = ok ? 1 : 0;
      if (seen[what] === 1 || seen[what] === value) return;
      seen[what] = value;
      try {
        console.log('ANIKETOS:diag|' + component + '|' + what + '|' + value +
                    '|' +
                    String(detail === undefined ? '' : detail)
                        .replace(/[^ -~]/g, '?').slice(0, 120));
      } catch (e) {}
    };
    diag.summary = function (required, optional, what) {
      try {
        var missing = [], later = [], i;
        for (i = 0; i < required.length; i++)
          if (seen[required[i]] !== 1) {
            diag(required[i], false, 'not found in the first seconds');
            missing.push(required[i]);
          }
        for (i = 0; optional && i < optional.length; i++)
          if (seen[optional[i]] !== 1) later.push(optional[i]);
        var modules = globalThis.__aniketosModules;
        diag(what || 'summary', !missing.length,
             'modules: ' + (modules && modules.describe ? modules.describe()
                                                        : 'no capture') +
             '; ' +
             (missing.length ? 'missing: ' + missing.join(',')
                             : 'all ' + required.length + ' found') +
             (later.length ? '; not loaded yet: ' + later.join(',') : ''));
      } catch (e) {}
    };
    return diag;
  };
})();
(function () {
  if (typeof globalThis.__aniketosModules === 'function') return;
  var listeners = [];
  var state = { table: null, size: 0, route: '', bare: false, chunks: 0,
                metro: 0 };
  var tables = [];
  function notify(module, id) {
    if (!module || typeof module !== 'object' || module.__aniketosSeen) return;
    try {
      Object.defineProperty(module, '__aniketosSeen', { value: true });
    } catch (e) { return; }
    for (var i = 0; i < listeners.length; i++)
      try { listeners[i](module, id); } catch (e) {}
  }
  function wrapFactory(factory, id) {
    var wrapped = function () {
      var args = arguments, module = null, i;
      for (i = 0; i + 1 < args.length; i++)
        if (args[i] && typeof args[i] === 'object' &&
            args[i].exports === args[i + 1]) {
          module = args[i];
          break;
        }
      if (i === 0 && typeof args[2] === 'function' && args[2].m)
        capture(args[2], 'chunk', module);
      var result = factory.apply(this, args);
      notify(module, id);
      return result;
    };
    wrapped.__aniketosWrap = true;
    return wrapped;
  }
  function count(table) {
    var total = 0;
    for (var id in table) if (typeof table[id] === 'function') total++;
    return total;
  }
  function capture(req, route, running) {
    var table = req.m;
    if (!table || typeof table !== 'object' || tables.indexOf(table) >= 0)
      return;
    tables[tables.length] = table;
    try {
      for (var id in table)
        if (typeof table[id] === 'function' && !table[id].__aniketosWrap)
          table[id] = wrapFactory(table[id], id);
      var size = count(table);
      if (size > state.size) {
        state.size = size;
        state.table = table;
        state.route = route;
      }
      var cache = req.c;
      if (cache && typeof cache === 'object')
        for (var key in cache) {
          var module = cache[key];
          if (module && module !== running && module.l !== false &&
              module.loaded !== false)
            notify(module, key);
        }
    } catch (e) {}
  }
  function isChunk(chunk) {
    var ids = chunk[0], modules = chunk[1], i;
    if (chunk.length > 5 || !Array.isArray(ids) || !ids.length || !modules ||
        typeof modules !== 'object')
      return false;
    for (i = 0; i < ids.length; i++)
      if (typeof ids[i] !== 'number' && typeof ids[i] !== 'string')
        return false;
    for (i in modules)
      if (typeof modules[i] !== 'function' || modules[i].length > 3)
        return false;
    return true;
  }
  function wrapChunk(modules) {
    state.chunks++;
    for (var id in modules) {
      var factory = modules[id];
      if (factory.__aniketosWrap) continue;
      var wrapped = wrapFactory(factory, id);
      modules[id] = wrapped;
      for (var t = 0; t < tables.length; t++)
        if (tables[t][id] === factory) tables[t][id] = wrapped;
    }
  }
  var originalCall = Function.prototype.call;
  var originalPush = Array.prototype.push;
  var hold = 8000, since = 0;
  function release() {
    var left = hold - (Date.now() - since);
    if (left > 0) {
      setTimeout(release, left);
      return;
    }
    if (Function.prototype.call === callTrap)
      Function.prototype.call = originalCall;
    if (Array.prototype.push === pushTrap) Array.prototype.push = originalPush;
  }
  function callTrap(thisArg, module, exports, req) {
    if (!since && typeof setTimeout === 'function') {
      since = Date.now();
      setTimeout(release, hold);
    }
    if (arguments.length >= 4 && typeof req === 'function' && module &&
        typeof module === 'object' && module.exports === exports &&
        exports === thisArg && !this.__aniketosWrap) {
      if (req.m) capture(req, 'call', module); else state.bare = true;
      var result = originalCall.apply(this, arguments);
      notify(module, module.i !== undefined ? module.i : module.id);
      return result;
    }
    return originalCall.apply(this, arguments);
  }
  function pushTrap(chunk) {
    if (arguments.length === 1 && Array.isArray(chunk) && chunk.length >= 2 &&
        isChunk(chunk))
      try { wrapChunk(chunk[1]); } catch (e) {}
    return originalPush.apply(this, arguments);
  }
  function watchArray(array) {
    if (!Array.isArray(array) || array.__aniketosPush) return;
    var push = null;
    Object.defineProperty(array, '__aniketosPush', { value: true });
    Object.defineProperty(array, 'push', {
      configurable: true,
      get: function () { return push || pushTrap; },
      set: function (fn) {
        push = typeof fn !== 'function' ? fn : function (chunk) {
          if (Array.isArray(chunk) && chunk.length >= 2 && isChunk(chunk))
            try { wrapChunk(chunk[1]); } catch (e) {}
          return fn.apply(this, arguments);
        };
      }
    });
  }
  pushTrap.bind = function (array) {
    try { watchArray(array); } catch (e) {}
    return Function.prototype.bind.apply(this, arguments);
  };
  Function.prototype.call = callTrap;
  Array.prototype.push = pushTrap;
  function wrapDefine(define) {
    if (typeof define !== 'function') return define;
    return function (factory, id) {
      if (typeof factory !== 'function') return define.apply(this, arguments);
      state.metro++;
      var args = Array.prototype.slice.apply(arguments);
      args[0] = wrapFactory(factory, id);
      return define.apply(this, args);
    };
  }
  var define = wrapDefine(globalThis.__d);
  try {
    Object.defineProperty(globalThis, '__d', {
      configurable: true, enumerable: false,
      get: function () { return define; },
      set: function (value) { define = wrapDefine(value); }
    });
  } catch (e) {}
  function describe() {
    var parts = [];
    if (state.metro) parts[parts.length] = 'metro(__d, ' + state.metro + ')';
    if (state.table)
      parts[parts.length] =
          'webpack(' + state.route + ', ' + count(state.table) + ')';
    else if (state.bare || state.chunks)
      parts[parts.length] =
          'webpack(' + (state.bare ? 'bare' : 'chunk') + ', 0)';
    return parts.join('+') || 'none seen';
  }
  globalThis.__aniketosModules = function (onModule, diag, what, holdMs) {
    var first = true;
    if (holdMs > hold) hold = holdMs;
    listeners[listeners.length] = function (module, id) {
      if (first) {
        first = false;
        if (diag) diag(what || 'module system', true, describe());
      }
      onModule(module, id);
    };
  };
  globalThis.__aniketosModules.describe = describe;
})();)JS"
