R"JS((function () {
  if (typeof globalThis === 'undefined')
    (function () { this.globalThis = this; })();
  var cfg = globalThis.__aniketosInfo;
  if (!cfg || globalThis.__aniketosInfoOn) return;
  globalThis.__aniketosInfoOn = true;
  var modules = { React: null, ops: null, linking: null };
  var state = { titleId: null, asked: false, rows: null, owners: [],
                warned: false };
  var keys = ['CONTENT_ID', '_ps_platform', 'VERSION', 'SYSTEM_VER',
              'SYSTEM_VER_PPR', 'SDK_VERSION', '_org_path', '_metadata_path',
              '#_install_time', '#_last_access_time', '#_booted'];
  function log(message) {
    try { console.log('ANIKETOS info ' + message); } catch (e) {}
  }
  var diag = (globalThis.__aniketosDiag || function () {
    var noop = function () {};
    noop.summary = noop;
    return noop;
  })('ContentInfo');
  function ownValue(o, name) {
    try {
      var descriptor = Object.getOwnPropertyDescriptor(o, name);
      return descriptor && 'value' in descriptor ? descriptor.value
                                                 : undefined;
    } catch (e) { return undefined; }
  }
  function inspectExports(o) {
    if (!o || (typeof o !== 'object' && typeof o !== 'function')) return;
    try {
      if (!modules.React &&
          typeof ownValue(o, 'createElement') === 'function' &&
          typeof ownValue(o, 'cloneElement') === 'function' &&
          ownValue(o, 'Fragment')) {
        modules.React = o;
        diag('React', true, 'createElement, cloneElement, Fragment');
      }
      var ops = ownValue(o, 'AppInfoOperation');
      if (!modules.ops && ops && typeof ops.getAppInfo === 'function' &&
          typeof ops.createAdapter === 'function' &&
          typeof ops.deleteAdapter === 'function') {
        modules.ops = ops;
        diag('AppInfoOperation', true,
             'getAppInfo, createAdapter, deleteAdapter');
      }
      if (!modules.linking && typeof o.getInitialURL === 'function' &&
          typeof o.openURLArg === 'function' &&
          typeof o.openTask === 'function') {
        modules.linking = o;
        diag('LinkingPS', true, 'getInitialURL, openURLArg, openTask');
      }
    } catch (e) {}
  }
  var originalCall = Function.prototype.call;
  var hooked = false;
  function wrapFactories(require) {
    var factories = require.m;
    function wrap(factory) {
      return function (module, exports, req) {
        var result = factory.call(this, module, exports, req);
        inspectExports(module && module.exports);
        if (module && module.exports)
          inspectExports(module.exports['default']);
        return result;
      };
    }
    for (var id in factories)
      if (typeof factories[id] === 'function')
        factories[id] = wrap(factories[id]);
  }
  Function.prototype.call = function (thisArg, module, exports, require) {
    if (!hooked && arguments.length === 4 && typeof require === 'function' &&
        module && typeof module === 'object' && module.exports === exports &&
        exports === thisArg && require.m && require.c) {
      hooked = true;
      Function.prototype.call = originalCall;
      try {
        wrapFactories(require);
      } catch (e) {
        log('hook failed: ' + e);
      }
      var result =
          originalCall.call(this, thisArg, module, exports, require);
      inspectExports(module.exports);
      return result;
    }
    return originalCall.apply(this, arguments);
  };
  function resolveTitleId() {
    if (state.titleId) return state.titleId;
    var url = '';
    try { url = String(modules.linking.initialURL || ''); } catch (e) {}
    var match = /[?&]titleId=([A-Za-z0-9]{9})(?:&|$)/.exec(url);
    diag('LinkingPS.initialURL titleId', !!match,
         match ? '' : url ? 'no titleId= in the initial URL' : 'no initial URL');
    if (match) state.titleId = match[1];
    else if (!state.warned) {
      state.warned = true;
      log('no title in ' + url);
    }
    return state.titleId;
  }
  function toText(value) {
    return value === null || value === undefined ? '' : String(value);
  }
  function bcdPair(n) {
    return (n >> 4) < 10 && (n & 15) < 10 ? (n >> 4) * 10 + (n & 15) : -1;
  }
  function formatRelease(major, minor) {
    var a = bcdPair(major), b = bcdPair(minor);
    if (a < 0 || b < 0 || (a === 0 && b === 0)) return '';
    return a + '.' + (b < 10 ? '0' + b : b);
  }
  function formatRelease64(value) {
    var t = toText(value);
    if (/^0x[0-9a-fA-F]{16}$/.test(t))
      return formatRelease(parseInt(t.substr(2, 2), 16),
                           parseInt(t.substr(4, 2), 16));
    var n = Number(t);
    if (!(n > 0)) return '';
    var top = Math.floor(n / 281474976710656);
    return formatRelease(Math.floor(top / 256) % 256, top % 256);
  }
  function formatRelease32(value) {
    var n = Number(toText(value));
    if (!(n > 0) || n > 4294967295) return '';
    return formatRelease(Math.floor(n / 16777216) % 256,
                         Math.floor(n / 65536) % 256);
  }
  function parseTimestamp(value) {
    var match =
        /^(\d{4})-(\d\d)-(\d\d) (\d\d):(\d\d)(?::(\d\d))?/.exec(toText(value));
    return match ? Date.UTC(+match[1], +match[2] - 1, +match[3], +match[4],
                            +match[5], +(match[6] || 0))
                 : NaN;
  }
  function formatDate(value) {
    var time = parseTimestamp(value);
    if (isNaN(time)) return '';
    var d = new Date(time);
    function two(n) { return n < 10 ? '0' + n : String(n); }
    return d.getFullYear() + '-' + two(d.getMonth() + 1) + '-' +
           two(d.getDate()) + ' ' + two(d.getHours()) + ':' +
           two(d.getMinutes());
  }
  function formatRegion(contentId) {
    var match = /^([UEJH])P\d{4}-/.exec(contentId);
    return match && cfg.regions[match[1]]
               ? cfg.regions[match[1]] + ' (' + contentId.substr(0, 2) + ')'
               : '';
  }
  function buildRows(item, id) {
    var rows = [];
    function add(key, value) {
      if (value && cfg.labels[key])
        rows.push({ key: key, label: cfg.labels[key], value: value });
    }
    var contentId = toText(item.CONTENT_ID);
    var platform = toText(item._ps_platform);
    var ps4 = platform === '1';
    add('titleId', id);
    add('contentId', contentId);
    add('region', formatRegion(contentId));
    add('platform', ps4 ? 'PS4' : platform === '0' ? 'PS5' : '');
    if (ps4) add('masterVersion', toText(item.VERSION));
    add('systemVersion', ps4 ? formatRelease32(item.SYSTEM_VER)
                             : formatRelease64(item.SYSTEM_VER_PPR));
    add('sdkVersion', formatRelease64(item.SDK_VERSION));
    add('path', toText(item._org_path));
    add('mountedFrom', toText(cfg.links && cfg.links[id]));
    add('metadataPath', toText(item._metadata_path));
    add('installed', formatDate(item['#_install_time']));
    if (toText(item['#_booted']) === '1' ||
        parseTimestamp(item['#_last_access_time']) -
                parseTimestamp(item['#_install_time']) >
            60000)
      add('lastUsed', formatDate(item['#_last_access_time']));
    return rows;
  }
  function redrawOwners() {
    for (var i = 0; i < state.owners.length; i++) {
      try {
        state.owners[i].forceUpdate();
      } catch (e) {
        log('redraw: ' + e);
      }
    }
  }
  function releaseAdapter(ctx) {
    try { modules.ops.deleteAdapter(ctx); } catch (e) {}
  }
  function requestInfo(id) {
    if (state.asked) return;
    state.asked = true;
    var ctx = null;
    try { ctx = modules.ops.createAdapter({}).ctxId; } catch (e) {
      log('adapter: ' + e);
    }
    diag('AppInfoOperation.createAdapter', typeof ctx === 'number',
         typeof ctx === 'number' ? '' : 'answer without a numeric ctxId');
    if (typeof ctx !== 'number') {
      if (ctx !== null && ctx !== undefined) releaseAdapter(ctx);
      log('no adapter');
      return;
    }
    var asked;
    try {
      asked = modules.ops.getAppInfo(ctx, id, keys);
    } catch (e) {
      releaseAdapter(ctx);
      log('query: ' + e);
      diag('AppInfoOperation.getAppInfo', false, 'threw: ' + e);
      return;
    }
    try {
      asked.then(function (result) {
        releaseAdapter(ctx);
        diag('AppInfoOperation.getAppInfo', !!(result && result.item),
             result && result.item ? '' : 'answer without an item');
        state.rows = buildRows((result && result.item) || {}, id);
        log(id + ': ' + state.rows.length + ' rows');
        redrawOwners();
      }, function (e) {
        releaseAdapter(ctx);
        log('query failed: ' + e);
        diag('AppInfoOperation.getAppInfo', false, 'rejected: ' + e);
      });
    } catch (e) {
      releaseAdapter(ctx);
      log('query: ' + e);
      diag('AppInfoOperation.getAppInfo', false, 'threw: ' + e);
    }
  }
  function appendRows(list, owner) {
    var props = owner && owner.props;
    if (!props || list.__aniketosRows || props.isPsNow ||
        !props.isContentDataReady)
      return;
    if (!modules.React || !modules.ops || !modules.linking) {
      if (!modules.ops)
        diag('AppInfoOperation', false,
             'content data ready, module not seen');
      if (!state.warned) {
        state.warned = true;
        log('modules missing react=' + !!modules.React +
            ' ops=' + !!modules.ops + ' linking=' + !!modules.linking);
      }
      return;
    }
    var id = resolveTitleId();
    if (!id) return;
    requestInfo(id);
    var template = list[0];
    if (!state.rows || !state.rows.length) return;
    var shaped = !!(template && template.firstLineLabel &&
                    template.firstLineValue);
    diag('infoList row', shaped,
         shaped ? '' : 'first row without firstLineLabel, firstLineValue');
    if (!shaped) return;
    Object.defineProperty(list, '__aniketosRows', { value: true });
    for (var i = 0; i < state.rows.length; i++) {
      var row = state.rows[i];
      list.push({
        testID: 'aniketos-info-' + row.key,
        firstLineLabel: modules.React.cloneElement(template.firstLineLabel,
                                                   { children: row.label }),
        firstLineValue: modules.React.cloneElement(template.firstLineValue,
                                                   { children: row.value })
      });
    }
  }
  function watchList(list, owner) {
    if (!Array.isArray(list) || list.__aniketos) return list;
    try {
      Object.defineProperty(list, '__aniketos', { value: true });
      Object.defineProperty(list, 'map', {
        configurable: true, enumerable: false, writable: true,
        value: function () {
          try {
            appendRows(list, owner);
          } catch (e) {
            log('rows: ' + e);
          }
          return Array.prototype.map.apply(list, arguments);
        }
      });
    } catch (e) {
      log('list: ' + e);
    }
    return list;
  }
  try {
    Object.defineProperty(Object.prototype, 'infoList', {
      configurable: true, enumerable: false,
      get: function () { return undefined; },
      set: function (value) {
        var owner = this;
        diag('infoList', Array.isArray(value),
             Array.isArray(value) ? '' : 'a component stored a non-array');
        var current = watchList(value, owner);
        if (state.owners.indexOf(owner) < 0) state.owners.push(owner);
        try {
          Object.defineProperty(owner, 'infoList', {
            configurable: true, enumerable: true,
            get: function () { return current; },
            set: function (next) { current = watchList(next, owner); }
          });
        } catch (e) {
          log('store infoList: ' + e);
        }
      }
    });
  } catch (e) {
    log('watch infoList: ' + e);
    diag('watch infoList', false, 'Object.prototype setter: ' + e);
  }
  if (typeof setTimeout === 'function')
    setTimeout(function () {
      diag.summary(['module system', 'React', 'LinkingPS', 'infoList'],
                   ['AppInfoOperation', 'LinkingPS.initialURL titleId',
                    'AppInfoOperation.getAppInfo', 'infoList row']);
    }, 8000);
  log('installed');
})();)JS"
