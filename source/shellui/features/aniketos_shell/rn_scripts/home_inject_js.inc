R"JS((function () {
  var cfg = globalThis.__aniketosConfig;
  if (!cfg || globalThis.__aniketos) return;
  var shell = globalThis.__aniketos = { patched: {}, errors: 0, tabCtx: {} };
  var HOME = cfg.app === 'home';
  function log(message) {
    try {
      console.log(message.charAt(0) === ':' ? 'ANIKETOS' + message
                                           : 'ANIKETOS ' + message);
    } catch (e) {}
  }
  var diag = (globalThis.__aniketosDiag || function () {
    var noop = function () {};
    noop.summary = noop;
    return noop;
  })(HOME ? 'HomeScript' : 'ControlCenterScript');
  function once(name, id) {
    if (shell.patched[name]) return false;
    shell.patched[name] = id;
    diag(name, true, 'module ' + id);
    return true;
  }
  var extraTabs = HOME && Array.isArray(cfg.tabs) ? cfg.tabs : [];
  function findExtraTab(name) {
    for (var i = 0; i < extraTabs.length; i++)
      if (extraTabs[i].id === name) return extraTabs[i];
    return null;
  }
  function wrapAccessor(accessor, id) {
    var original = accessor.setSearchCondition;
    if (typeof original !== 'function' || original.__aniketos) return;
    var wrapped = function (ctxId, condition) {
      var extra = !shell.off && condition &&
                  findExtraTab(condition.filterTypeDispLocationSpace);
      if (extra) shell.tabCtx[ctxId] = extra.id;
      else delete shell.tabCtx[ctxId];
      if (extra) {
        var copy = {};
        for (var key in condition) copy[key] = condition[key];
        copy.filterTypeDispLocationSpace = 'game';
        copy.contentLimit = extra.limit;
        arguments[1] = copy;
      }
      return original.apply(this, arguments);
    };
    wrapped.__aniketos = true;
    try {
      accessor.setSearchCondition = wrapped;
    } catch (e) {
      log('accessor not writable: ' + e);
      return;
    }
    if (accessor.setSearchCondition === wrapped)
      once('AppBrowseItemAccessor.setSearchCondition', id);
  }
  function patchStockCaptions(text, id) {
    var stock = cfg.stockCaptions;
    if (!HOME || !stock || !text || typeof text !== 'object') return;
    for (var key in stock) {
      var name = stock[key][0], glyph = stock[key][1];
      if (!name && !glyph) continue;
      var descriptor = Object.getOwnPropertyDescriptor(text, key);
      if (!descriptor || (descriptor.get && descriptor.get.__aniketos))
        continue;
      if (!descriptor.configurable) {
        log('caption of ' + key + ' is fixed; left as it is');
        continue;
      }
      var original = descriptor.get ? descriptor.get : (function (v) {
        return function () { return v; };
      })(descriptor.value);
      try {
        var getter = (function (get, name, glyph) {
          return function () {
            if (shell.off) return get.call(this);
            if (name) return name;
            var v = get.call(this), React = shell.React;
            if (typeof v === 'string' || typeof v === 'number')
              return glyph + ' ' + v;
            if (React && typeof React.isValidElement === 'function' &&
                React.isValidElement(v))
              return [glyph + ' ', v];
            if (!shell.captionKept) {
              shell.captionKept = true;
              log('caption is not an element; glyph left out');
            }
            return v;
          };
        })(original, name, glyph);
        getter.__aniketos = true;
        Object.defineProperty(text, key, {
          configurable: true, enumerable: descriptor.enumerable, get: getter,
          set: descriptor.set
        });
        once('stockCaption.' + key, id);
      } catch (e) {
        log('caption of ' + key + ' not replaced: ' + e);
      }
    }
  }
  function patchObject(o, id) {
    if (!o || (typeof o !== 'object' && typeof o !== 'function')) return;
    patchStockCaptions(o.textBySpaceId, id);
    var ids = o.spaceIds;
    if (Array.isArray(ids) && !shell.spaceIds &&
        (ids.indexOf('game') >= 0 || ids.indexOf('media') >= 0))
      shell.spaceIds = ids;
    var isSpaces = Array.isArray(ids) && ids === shell.spaceIds;
    var text = o.textBySpaceId;
    var labels = o.accessibilityLabelsBySpaceId;
    for (var i = 0; i < extraTabs.length; i++) {
      var extra = extraTabs[i];
      if (isSpaces && ids.indexOf(extra.id) < 0) {
        ids.push(extra.id);
        once('spaceIds', id);
      }
      if (text && typeof text === 'object' && !(extra.id in text)) {
        text[extra.id] = extra.caption;
        once('textBySpaceId', id);
      }
      if (labels && typeof labels === 'object' && !(extra.id in labels)) {
        labels[extra.id] = extra.label;
        once('accessibilityLabelsBySpaceId', id);
      }
    }
    if (isSpaces && Array.isArray(cfg.hiddenTabs)) {
      for (var hi = 0; hi < cfg.hiddenTabs.length; hi++) {
        var hidden = cfg.hiddenTabs[hi];
        var hiddenAt = ids.indexOf(hidden);
        if (hiddenAt >= 0) {
          ids.splice(hiddenAt, 1);
          once('spaceHidden', id);
        }
      }
    }
    if (isSpaces && Array.isArray(cfg.tabOrder) && cfg.tabOrder.length) {
      var desired = [];
      for (var oi = 0; oi < cfg.tabOrder.length; oi++) {
        var space = cfg.tabOrder[oi];
        if (ids.indexOf(space) >= 0 && desired.indexOf(space) < 0)
          desired.push(space);
      }
      for (var ii = 0; ii < ids.length; ii++)
        if (desired.indexOf(ids[ii]) < 0)
          desired.push(ids[ii]);
      if (desired.length === ids.length) {
        var changedOrder = false;
        for (var di = 0; di < ids.length; di++)
          if (ids[di] !== desired[di]) {
            ids[di] = desired[di];
            changedOrder = true;
          }
        if (changedOrder)
          once('spaceOrder', id);
      }
    }
    var accessor = o.AppBrowseItemAccessor;
    if (accessor && (typeof accessor === 'object' ||
                     typeof accessor === 'function'))
      wrapAccessor(accessor, id);
  }
  function findReact(o, id) {
    if (!shell.React && o && typeof o.createElement === 'function' &&
        typeof o.memo === 'function' && o.Fragment) {
      shell.React = o;
      diag('React', true, 'module ' + id);
    }
  }
  function patchIcons(o, id) {
    if (!cfg.icon || shell.patched.icon || !o) return;
    var Search = o.Search;
    if (!Search || !o.Settings || !o.Profile) return;
    var inner = typeof Search === 'function' ? Search : Search && Search.type;
    if (typeof inner !== 'function') return;
    var press = function () { log(':menu'); };
    var Both = function AniketosIcon(props) {
      var React = shell.React;
      var search = inner(props || {});
      if (!React) return search;
      if (!drawable(search)) return null;
      if (shell.off || !cfg.icon || !search || !search.type) return search;
      var own = {};
      for (var key in search.props) own[key] = search.props[key];
      own.iconId = cfg.glyph || { uri: cfg.icon };
      own.onPress = press;
      own.title = '';
      own.key = 'aniketos';
      if (!shell.IconBoundary) shell.IconBoundary = makeIconBoundary(React);
      return React.createElement(React.Fragment, null, search,
          React.createElement(shell.IconBoundary, { key: 'aniketos' },
              React.createElement(search.type, own)));
    };
    var replacement = shell.React ? shell.React.memo(Both) : Both;
    try {
      o.Search = replacement;
    } catch (e) {}
    if (o.Search !== replacement) {
      try {
        Object.defineProperty(o, 'Search', {
          enumerable: true, configurable: true,
          get: function () { return replacement; }
        });
      } catch (e) {
        log('Search not replaceable: ' + e);
        return;
      }
    }
    if (o.Search === replacement) once('icon', id);
  }
  function patchLamps(o, id) {
    var table = o && o.default;
    if (shell.patched.lamps || !table || typeof table !== 'object' ||
        !table.online || !table.busy || !table.appearOffline ||
        !('unavailable' in table) || !table.online.iconId)
      return;
    if (typeof Proxy !== 'function') {
      log('lamps: no Proxy');
      return;
    }
    var view = new Proxy(table, {
      get: function (target, key) {
        var forced = !shell.off && cfg.presence && target[cfg.presence];
        if (forced &&
            (key === 'none' || key === 'unavailable' ||
             key === 'appearOffline'))
          return forced;
        return target[key];
      }
    });
    try {
      o.default = view;
    } catch (e) {}
    if (o.default !== view) {
      try {
        Object.defineProperty(o, 'default', {
          enumerable: true, configurable: true,
          get: function () { return view; }
        });
      } catch (e) {
        log('lamps not replaceable: ' + e);
        return;
      }
    }
    if (o.default === view) once('lamps', id);
  }
  function patchTiles(o, id) {
    var percent = cfg.tileRounding;
    if (!HOME || typeof percent !== 'number' || percent < 0 ||
        shell.patched.tiles || !o)
      return;
    var sheet = o.default;
    if (!sheet || typeof sheet !== 'object') return;
    if (typeof o.EXPERIENCE_SIZE === 'number' &&
        typeof o.SCALED_EXP_SIZE === 'number' && o.EXPERIENCE_SIZE > 0 &&
        sheet.focusContainer &&
        typeof sheet.focusContainer.borderRadius === 'number') {
      shell.tileFocus = { style: sheet.focusContainer,
                          scale: o.SCALED_EXP_SIZE / o.EXPERIENCE_SIZE };
    }
    var wrap = sheet.imageWrapper, image = sheet.image;
    if (!wrap || !image || typeof wrap !== 'object' ||
        typeof image !== 'object' ||
        typeof wrap.borderRadius !== 'number' ||
        typeof image.width !== 'number' || typeof image.height !== 'number')
      return;
    if (wrap === image) {
      once('tiles', id + ' (byte patch)');
      return;
    }
    if (!shell.tileFocus) {
      diag('tiles', false, 'focus frame style not found');
      return;
    }
    var radius = Math.round(percent * (image.width / 2) / 100);
    try {
      var round = { width: image.width, height: image.height,
                    borderRadius: radius, overflow: 'hidden' };
      for (var key in round) {
        wrap[key] = round[key];
        image[key] = round[key];
      }
      shell.tileFocus.style.borderRadius = radius * shell.tileFocus.scale;
    } catch (e) {
      diag('tiles', false, 'styles fixed: ' + e);
      return;
    }
    if (wrap.borderRadius === radius && image.overflow === 'hidden')
      once('tiles', id);
    else diag('tiles', false, 'styles did not take the corner');
  }
  var tabs = { watch: !!cfg.tabsWatch, rev: -1, listeners: [], nm: null,
               asking: false, presence: cfg.presence || '' };
  function tabsState() {
    var nm = tabs.nm;
    if (!nm || typeof nm.Get !== 'function') return Promise.resolve(null);
    var asked;
    try {
      asked = nm.Get({ keys: ['aniketos.home_tabs'] });
    } catch (e) {
      return Promise.resolve(null);
    }
    return Promise.resolve(asked).then(function (answer) {
      if (typeof answer !== 'string') return null;
      try {
        var state = JSON.parse(answer);
        return state && typeof state.rev === 'number' ? state : null;
      } catch (e) {
        return null;
      }
    }, function () { return null; });
  }
  function refreshRows() {
    for (var i = 0; i < tabs.listeners.length; i++) {
      try {
        tabs.listeners[i]();
      } catch (e) {
        log('tabs: refresh ' + e);
      }
    }
  }
  function askTabs() {
    if (tabs.asking) return;
    tabs.asking = true;
    tabsState().then(function (state) {
      tabs.asking = false;
      if (!state) return;
      var appearanceChanged = false;
      if (typeof state.presence === 'string' &&
          state.presence !== tabs.presence) {
        tabs.presence = state.presence;
        cfg.presence = state.presence;
        appearanceChanged = true;
      }
      if (tabs.rev >= 0 && state.rev !== tabs.rev) refreshRows();
      tabs.rev = state.rev;
      if (appearanceChanged && HOME && shell.rootGuard) {
        try { shell.rootGuard.forceUpdate(); } catch (e) {
          log('presence redraw: ' + e);
        }
      }
    }, function () { tabs.asking = false; });
  }
  var webTiles = { rev: cfg.webTiles ? cfg.webTiles.rev : 0,
                   tiles: cfg.webTiles ? cfg.webTiles.tiles : [],
                   asking: false, raw: '' };
  function tileLink(url) {
    return 'pscontrolcenter:main?target=action-card&type=ActionCardWebBrowser' +
           '&mode=selected&anchor=' +
           encodeURIComponent(JSON.stringify({ vertical: 'center',
                                               horizontal: 'center' })) +
           '&param=' +
           encodeURIComponent(JSON.stringify({
             url: url, hideHeader: true,
             webviewProps: { aniketosFull: url } }));
  }
  function isTile(titleId) {
    for (var i = 0; i < webTiles.tiles.length; i++)
      if (webTiles.tiles[i].id === titleId) return true;
    return false;
  }
  shell.isHostTile = isTile;
  var stockSeen = { game: '', media: '' };
  function reportStock(results, spaces) {
    if (!Array.isArray(results) || !Array.isArray(spaces)) return;
    var parts = [];
    for (var s = 0; s < 2; s++) {
      var name = s === 0 ? 'game' : 'media';
      var at = spaces.indexOf(name);
      var row = at >= 0 ? results[at] : null;
      if (!row || !Array.isArray(row.items)) continue;
      var ids = [];
      for (var i = 0; i < row.items.length; i++) {
        var titleId = row.items[i] && row.items[i].titleId;
        if (typeof titleId === 'string' &&
            /^[A-Za-z0-9]{9}$/.test(titleId) && ids.indexOf(titleId) < 0)
          ids.push(titleId);
      }
      var text = ids.join(',');
      if (text === stockSeen[name]) continue;
      stockSeen[name] = text;
      parts.push(name + '|' + text);
    }
    if (parts.length) log(':tabs|' + parts.join('|'));
  }
  function addTiles(results, spaces) {
    var row = results && Array.isArray(spaces) &&
              results[spaces.indexOf('media')];
    if (!row || !Array.isArray(row.items)) return;
    var rows = [];
    for (var i = 0; i < webTiles.tiles.length; i++) {
      var tile = webTiles.tiles[i];
      rows.push({ titleId: tile.id, titleName: tile.name,
                  deeplinkUri: tileLink(tile.url),
                  icon0PathWithTs: tile.icon || undefined,
                  pinnedStatus: 'notPinnable' });
    }
    row.items = rows.concat(row.items);
  }
  var gameIcons = cfg.gameIcons || { on: false, icons: {} };
  function useIcons(results) {
    if (!gameIcons.on || !Array.isArray(results)) return;
    for (var r = 0; r < results.length; r++) {
      var items = results[r] && results[r].items;
      if (!Array.isArray(items)) continue;
      for (var i = 0; i < items.length; i++) {
        var item = items[i];
        var path = item && gameIcons.icons[item.titleId];
        if (path) item.icon0PathWithTs = path;
      }
    }
  }
  function askTiles() {
    var nm = tabs.nm;
    if (webTiles.asking || !nm || typeof nm.Get !== 'function') return;
    webTiles.asking = true;
    var asked;
    try {
      asked = nm.Get({ keys: ['aniketos.web_tiles'] });
    } catch (e) {
      webTiles.asking = false;
      return;
    }
    Promise.resolve(asked).then(function (answer) {
      webTiles.asking = false;
      if (typeof answer !== 'string' || answer === webTiles.raw) return;
      webTiles.raw = answer;
      var state = JSON.parse(answer);
      if (!state || state.rev === webTiles.rev ||
          !Array.isArray(state.tiles))
        return;
      webTiles.rev = state.rev;
      webTiles.tiles = state.tiles;
      refreshRows();
    }).then(null, function (e) {
      webTiles.asking = false;
      log('tiles: ' + e);
    });
  }
  function watchRows() {
    var ask = function () {
      if (shell.off || inBackground(ask)) return;
      setTimeout(ask, 2000);
      if (tabs.watch) askTabs();
      if (!tabs.listeners.length) return;
      askTiles();
    };
    setTimeout(ask, 2000);
  }
  function patchTitles(o, id) {
    var store = o && o.default;
    if (!HOME || shell.patched.titles || !store ||
        typeof store.fetchTitleByUserId !== 'function' ||
        typeof store.addListener !== 'function')
      return;
    var query = store.fetchTitleByUserId;
    store.fetchTitleByUserId = function () {
      if (shell.off) return query.apply(this, arguments);
      return Promise.resolve(query.apply(this, arguments)).then(
          function (rows) {
            try {
              addTiles(rows, o.spaceIds);
            } catch (e) {
              log('tiles: ' + e);
            }
            try {
              reportStock(rows, o.spaceIds);
            } catch (e) {
              log('stock: ' + e);
            }
            try {
              useIcons(rows);
            } catch (e) {
              log('icons: ' + e);
            }
            return rows;
          });
    };
    var touch = store.updateLastAccessTimeUser;
    if (typeof touch === 'function')
      store.updateLastAccessTimeUser = function (titleId) {
        if (shell.off || !isTile(titleId))
          return touch.apply(this, arguments);
      };
    var listen = store.addListener;
    store.addListener = function (handler) {
      if (typeof handler === 'function') tabs.listeners.push(handler);
      return listen.apply(this, arguments);
    };
    var unlisten = store.removeListener;
    if (typeof unlisten === 'function')
      store.removeListener = function (handler) {
        var at = tabs.listeners.indexOf(handler);
        if (at >= 0) tabs.listeners.splice(at, 1);
        return unlisten.apply(this, arguments);
      };
    once('titles', id);
    watchRows();
  }
  function patchCardSize(o, id) {
    if (cfg.app !== 'control-center' || shell.patched.cardSize || !o ||
        typeof o !== 'object')
      return;
    var descriptor =
        Object.getOwnPropertyDescriptor(o, 'normalizeSelectedSize');
    if (!descriptor || typeof descriptor.value !== 'function') return;
    var stock = descriptor.value;
    var wrapped = function (preset, height, width) {
      if (!shell.off && width === 1920 && height === 1080)
        return { preset: preset || null, height: height, width: width };
      return stock.apply(this, arguments);
    };
    try {
      o.normalizeSelectedSize = wrapped;
    } catch (e) {}
    var installed =
        Object.getOwnPropertyDescriptor(o, 'normalizeSelectedSize');
    if (installed && installed.value === wrapped) once('cardSize', id);
  }
  function patchHubViewer(o, id) {
    var use = o && o.useHubViewer;
    if (shell.patched.hubViewer || typeof use !== 'function') return;
    var wrapped = function () {
      var options = arguments[0];
      if (!shell.off && options && typeof options.onChange === 'function') {
        var change = options.onChange;
        if (!change.__aniketos) {
          if (shell.changeOf !== change) {
            shell.changeOf = change;
            shell.change = function (experience) {
              if (experience && typeof experience.spaceId === 'string')
                shell.space = experience.spaceId;
              return change.apply(this, arguments);
            };
            shell.change.__aniketos = true;
          }
          options.onChange = shell.change;
        }
      }
      return use.apply(this, arguments);
    };
    try {
      o.useHubViewer = wrapped;
    } catch (e) {}
    if (o.useHubViewer === wrapped) once('hubViewer', id);
  }
  function findScene(o, id) {
    if (shell.scene || !extraTabs.length || !o || typeof o !== 'object') return;
    var get = Object.getOwnPropertyDescriptor(o, 'getLocationScene');
    var set = Object.getOwnPropertyDescriptor(o, 'setLocationScene');
    if (get && set && typeof get.value === 'function' &&
        typeof set.value === 'function') {
      shell.scene = get.value;
      once('scene', id);
    }
  }
  function currentSpace(ids) {
    try {
      var scene = shell.scene ? shell.scene() : null;
      if (ids.indexOf(scene) >= 0) return scene;
    } catch (e) {}
    return shell.space;
  }
  function neighbour(step) {
    var ids = shell.spaceIds;
    if (!Array.isArray(ids)) return null;
    var space = currentSpace(ids);
    var at = ids.indexOf(space);
    var next = at < 0 ? -1 : at + step;
    return next >= 0 && next < ids.length ? ids[next] : null;
  }
  function patchSpaceFocus(o, id) {
    var use = o && o.useSpaceFocus;
    if (!HOME || shell.patched.spaceFocus || typeof use !== 'function') return;
    var cache = { right: null, left: null, go: null, value: null };
    var move = function (go, space) {
      try {
        var sound = shell.rn && shell.rn.SystemSoundPS;
        if (sound && typeof sound.playByID === 'function')
          sound.playByID('psfx_change_space');
      } catch (e) {}
      log('space ' + shell.space + ' -> ' + space);
      shell.space = space;
      go(space);
      return false;
    };
    var wrapped = function () {
      var focus = use.apply(this, arguments);
      if (shell.off) return focus;
      try {
        if (!focus || typeof focus.onRKeyDown !== 'function' ||
            typeof focus.onLKeyDown !== 'function' ||
            typeof focus.focusSpaceDefaultPosition !== 'function')
          return focus;
        var right = focus.onRKeyDown, left = focus.onLKeyDown;
        var go = focus.focusSpaceDefaultPosition;
        shell.go = go;
        if (cache.right !== right || cache.left !== left ||
            cache.go !== go) {
          cache.right = right;
          cache.left = left;
          cache.go = go;
          cache.value = {
            right: function (event) {
              var next =
                  event && event.keyEventType === 'Down' ? neighbour(1) : null;
              if (next) return move(go, next);
              return right.apply(this, arguments);
            },
            left: function (event) {
              var next =
                  event && event.keyEventType === 'Down' ? neighbour(-1) : null;
              if (next) return move(go, next);
              return left.apply(this, arguments);
            }
          };
        }
        var own = {};
        for (var key in focus) own[key] = focus[key];
        own.onRKeyDown = cache.value.right;
        own.onLKeyDown = cache.value.left;
        return own;
      } catch (e) {
        log('spaces: ' + e);
      }
      return focus;
    };
    try {
      o.useSpaceFocus = wrapped;
    } catch (e) {}
    if (o.useSpaceFocus === wrapped) once('spaceFocus', id);
  }
  function findNative(o, id) {
    if (tabs.nm || !o || typeof o !== 'object' || !('AppRegistry' in o))
      return;
    shell.rn = o;
    diag('react-native', true, 'module ' + id);
    try {
      var modules = o.NativeModules;
      if (modules && modules.VshNMRegistryModule)
        tabs.nm = modules.VshNMRegistryModule;
    } catch (e) {}
    diag('NativeModules.VshNMRegistryModule', !!tabs.nm,
         tabs.nm ? '' : 'react-native in module ' + id + ', module absent');
    if (tabs.nm)
      diag('VshNMRegistryModule.Get', typeof tabs.nm.Get === 'function',
           typeof tabs.nm.Get === 'function' ? ''
                                             : 'module present, no Get');
  }
  var background = { state: null, waiting: [], told: false };
  function resumePending(next) {
    if (next === 'background') return;
    var waiting = background.waiting;
    background.waiting = [];
    for (var i = 0; i < waiting.length; i++) {
      try {
        waiting[i]();
      } catch (e) {
        log('back: ' + e);
      }
    }
  }
  function inBackground(job) {
    try {
      if (background.state === null && shell.rn) {
        background.state = false;
        shell.rn.AppState.addEventListener('change', resumePending);
        background.state = shell.rn.AppState;
      }
      if (!background.state ||
          background.state.currentState !== 'background')
        return false;
    } catch (e) {
      background.state = false;
      log('app state: ' + e);
      return false;
    }
    if (background.waiting.indexOf(job) < 0) background.waiting.push(job);
    if (!background.told) {
      background.told = true;
      log(cfg.app + ' in the background: clock and asks wait');
    }
    return true;
  }
  var clock = { cfg: cfg.clock || null, rev: 0, raw: '', cache: null,
                component: null, shown: [], told: false, failed: false };
  function padTwo(n) { return n < 10 ? '0' + n : '' + n; }
  function clockTime(now, stock) {
    var c = clock.cfg, h = now.getHours(), mm = padTwo(now.getMinutes());
    var ss = padTwo(now.getSeconds());
    if (c.hour === 1)
      return padTwo(h) + ':' + mm + (c.seconds ? ':' + ss : '');
    if (c.hour === 2)
      return ((h % 12) || 12) + ':' + mm + (c.seconds ? ':' + ss : '') +
             ' ' + (h < 12 ? c.am : c.pm);
    var text = stock;
    try {
      if (clock.cache) text = clock.cache.toTime(now);
    } catch (e) {}
    if (typeof text !== 'string') return stock;
    return c.seconds
               ? text.replace(/(\d)([:.])(\d\d)(?!\d)/, '$1$2$3$2' + ss)
               : text;
  }
  function clockDate(now) {
    var c = clock.cfg, parts = [];
    var day = padTwo(now.getDate());
    var month = c.months ? c.months[now.getMonth()]
                         : padTwo(now.getMonth() + 1);
    var year = c.year ? '' + now.getFullYear() : '';
    if (c.order === 2) parts = [month, day, year];
    else if (c.order === 3) parts = [year, month, day];
    else parts = [day, month, year];
    var text = '';
    for (var i = 0; i < parts.length; i++)
      if (parts[i]) text += (text ? c.sep : '') + parts[i];
    if (c.weekdays) text = c.weekdays[now.getDay()] + ', ' + text;
    return text;
  }
  function fontSize(px) {
    if (!clock.sizes) {
      clock.sizes = [];
      var table = shell.rn && shell.rn.FontSizePS;
      for (var name in table)
        if (typeof table[name] === 'number' && table[name] > 0 &&
            name.indexOf('5X') < 0)
          clock.sizes.push(table[name]);
      diag('react-native.FontSizePS', clock.sizes.length > 0,
           clock.sizes.length ? clock.sizes.length + ' sizes'
                              : 'no sizes; the clock keeps its size');
    }
    var best = 0;
    for (var i = 0; i < clock.sizes.length; i++)
      if (!best || Math.abs(clock.sizes[i] - px) < Math.abs(best - px))
        best = clock.sizes[i];
    return best;
  }
  function hsv(h, s, v) {
    h = (h % 360 + 360) % 360;
    var c = v * s, x = c * (1 - Math.abs(h / 60 % 2 - 1)), i = h / 60;
    var rgb = i < 1 ? [c, x, 0] : i < 2 ? [x, c, 0] : i < 3 ? [0, c, x] :
              i < 4 ? [0, x, c] : i < 5 ? [x, 0, c] : [c, 0, x];
    return [rgb[0] + v - c, rgb[1] + v - c, rgb[2] + v - c];
  }
  function hex(v) {
    v = Math.round(Math.fround(Math.fround(v) * 255));
    v = Math.max(0, Math.min(255, v));
    return (v < 16 ? '0' : '') + v.toString(16);
  }
  function animColor() {
    var a = clock.cfg && clock.cfg.on && clock.cfg.anim;
    if (!a) return null;
    var ms = Math.max(0, Date.now() - a.o), rgb, p, k;
    if (a.m === 0) {
      ms -= ms % 50;
      rgb = hsv(a.h + ms / 1000 * a.sp * 45 % 360, a.s, a.v);
    } else {
      ms -= ms % 16;
      p = ms % 120000 * 0.001 * a.sp;
      if (a.m === 2) {
        k = 0.62 + 0.38 * (Math.sin(p * 3) * 0.5 + 0.5);
        rgb = [a.r * k, a.g * k, a.b * k];
      } else if (a.m === 3) {
        rgb = hsv(188 + Math.sin(p * 1.8) * 16, 0.9, 1);
      } else {
        rgb = hsv(p * 70, 1, 1);
      }
    }
    return '#' + hex(rgb[0]) + hex(rgb[1]) + hex(rgb[2]);
  }
  function makeIconBoundary(React) {
    function AniketosIconBoundary(props) {
      React.Component.call(this, props);
      this.state = { failed: shell.iconFailed === true };
    }
    var Boundary = AniketosIconBoundary;
    Boundary.prototype = Object.create(React.Component.prototype);
    Boundary.prototype.constructor = Boundary;
    Boundary.getDerivedStateFromError = function () {
      return { failed: true };
    };
    Boundary.prototype.componentDidCatch = function (error, info) {
      shell.iconFailed = true;
      try {
        var text = error && error.message ? error.message : String(error);
        var names = String(info && info.componentStack || '')
                        .replace(/^\s+|\s+$/g, '').split(/\n\s*/)
                        .slice(0, 3).map(function (line) {
                          return line.replace(/^(in|at) /, '')
                                     .replace(/ \(.*$/, '');
                        }).join('<');
        log('icon failed: ' + text + ' | ' + names);
        diag('icon drawn', false, text.slice(0, 60) + ' in ' + names);
      } catch (e) {}
    };
    Boundary.prototype.render = function () {
      return this.state.failed ? null : this.props.children;
    };
    return Boundary;
  }
  function makeBoundary(React) {
    function AniketosClockBoundary(props) {
      React.Component.call(this, props);
      this.state = { failed: false };
    }
    var Boundary = AniketosClockBoundary;
    Boundary.prototype = Object.create(React.Component.prototype);
    Boundary.prototype.constructor = Boundary;
    Boundary.getDerivedStateFromError = function () {
      return { failed: true };
    };
    Boundary.prototype.componentDidCatch = function (e) { clockFailed(e); };
    Boundary.prototype.render = function () {
      return this.state.failed ? this.props.fallback : this.props.children;
    };
    return Boundary;
  }
  function dressClock(element) {
    var React = shell.React, c = clock.cfg;
    var props = element && element.props;
    var text = props && props.children;
    if (!React || !text || !text.props || typeof props.testID !== 'string' ||
        text.props.testID !== props.testID + '-text' ||
        typeof text.props.children !== 'string')
      return element;
    clock.told = true;
    diag('clock element', true, 'View with a Text, testID ' + props.testID);
    if (!c || !c.on) return element;
    var now = new Date(), key;
    var own = {};
    for (key in text.props) own[key] = text.props[key];
    var moving = animColor();
    var look = { color: moving || c.tc };
    var size = c.ts > 0 ? fontSize(c.ts) : 0;
    if (size) look.fontSize = size;
    own.style = [text.props.style, look];
    own.children = clockTime(now, text.props.children);
    own.key = 'time';
    own.testID = text.props.testID + '.aniketos';
    var children = [React.createElement(text.type, own)];
    if (c.date) {
      var date = { position: 'absolute', top: '100%', left: -300, right: -300,
                   marginTop: c.gap, textAlign: 'center',
                   color: moving || c.dc };
      size = fontSize(c.ds);
      if (size) date.fontSize = size;
      children.push(React.createElement(text.type, {
        key: 'date', testID: props.testID + '-date', numberOfLines: 1,
        style: date, children: clockDate(now)
      }));
    }
    var view = {};
    for (key in props) view[key] = props[key];
    view.children = children;
    if (!clock.Boundary) clock.Boundary = makeBoundary(React);
    return React.createElement(clock.Boundary, { fallback: element },
                               React.createElement(element.type, view));
  }
  function clockKey() {
    var c = clock.cfg, now = new Date();
    if (!c || !c.on) return clock.rev;
    return clock.rev + '|' + clockTime(now, '') + '|' +
           (c.date ? clockDate(now) : '') + '|' + (animColor() || '');
  }
  function clockFailed(e) {
    if (!clock.failed) log('clock: ' + e);
    clock.failed = true;
  }
  function tickClock(redraw) {
    var timer = null, live = true;
    var schedule = function () {
      if (!live) return;
      var c = clock.cfg, unit = c && c.seconds ? 1000 : 60000;
      if (c && c.on)
        timer = setTimeout(step, c.anim ? 66 : unit - Date.now() % unit);
    };
    var step = function () {
      clearTimeout(timer);
      timer = null;
      if (clock.failed || shell.off || !live || inBackground(step)) return;
      try {
        redraw(clockKey());
      } catch (e) {
        clockFailed(e);
        return;
      }
      if (!live) return;
      schedule();
    };
    clock.shown.push(step);
    schedule();
    return function () {
      clearTimeout(timer);
      timer = null;
      live = false;
      var at = clock.shown.indexOf(step);
      if (at >= 0) clock.shown.splice(at, 1);
    };
  }
  function drawable(element) {
    return element === null || typeof element === 'string' ||
           typeof element === 'number' || shell.React.isValidElement(element);
  }
  function makeClock(inner) {
    var Clock = function AniketosClock(props) {
      var React = shell.React;
      var element = null, ok = false;
      try {
        element = inner(props);
        ok = drawable(element);
      } catch (e) {
        clockFailed(e);
      }
      var setKey = React.useState(null)[1];
      React.useEffect(function () { return tickClock(setKey); }, []);
      if (!ok) {
        clockFailed('not an element');
        return React.createElement(inner, props);
      }
      if (clock.failed || shell.off) return element;
      try {
        return dressClock(element);
      } catch (e) {
        clockFailed(e);
      }
      return element;
    };
    return shell.React.memo(Clock);
  }
  function dressClassClock(Stock) {
    var proto = Stock.prototype;
    if (proto.__aniketos) return Stock;
    var render = proto.render, mount = proto.componentDidMount,
        unmount = proto.componentWillUnmount;
    proto.render = function () {
      var element = render.apply(this, arguments);
      if (clock.failed || shell.off || !drawable(element)) return element;
      try {
        return dressClock(element);
      } catch (e) {
        clockFailed(e);
      }
      return element;
    };
    proto.componentDidMount = function () {
      var self = this, key = null;
      this.__aniketosStop = tickClock(function (next) {
        if (next !== key) {
          key = next;
          self.forceUpdate();
        }
      });
      if (mount) return mount.apply(this, arguments);
    };
    proto.componentWillUnmount = function () {
      if (this.__aniketosStop) {
        this.__aniketosStop();
        this.__aniketosStop = null;
      }
      if (unmount) return unmount.apply(this, arguments);
    };
    proto.__aniketos = true;
    return Stock;
  }
  function watchClock() {
    var later = function () {
      setTimeout(ask, clock.cfg && clock.cfg.hot ? 100 : 2000);
    };
    var ask = function () {
      var nm = tabs.nm, asked;
      if (shell.off || inBackground(ask)) return;
      if (!nm || typeof nm.Get !== 'function') return later();
      try {
        asked = nm.Get({ keys: ['aniketos.clock'] });
      } catch (e) {
        return later();
      }
      Promise.resolve(asked).then(function (answer) {
        later();
        if (typeof answer !== 'string' || answer === clock.raw) return;
        try {
          var next = JSON.parse(answer);
          if (!next || typeof next !== 'object') return;
          clock.raw = answer;
          clock.cfg = next;
          clock.rev++;
        } catch (e) {
          log('clock: ' + e);
          return;
        }
        for (var i = 0; i < clock.shown.length; i++) clock.shown[i]();
      }, later);
    };
    later();
  }
  function patchClockCache(o) {
    if (!clock.cache && o && typeof o.toTime === 'function' &&
        typeof o.onCacheUpdate === 'function' &&
        typeof o.updateCache === 'function') {
      clock.cache = o;
      diag('clockCache', true, 'toTime, onCacheUpdate, updateCache');
    }
  }
  function patchClock(module, id) {
    var exports = module && module.exports;
    if (!clock.cfg || shell.patched.clock || !exports ||
        typeof exports !== 'object' || !shell.React ||
        typeof shell.React.useState !== 'function')
      return;
    var descriptor = Object.getOwnPropertyDescriptor(exports, 'Clock');
    if (!descriptor || !(descriptor.get || descriptor.value)) return;
    var view = Object.create(exports);
    Object.defineProperty(view, 'Clock', {
      enumerable: true, configurable: true,
      get: function () {
        if (clock.component) return clock.component;
        var stock = descriptor.get ? descriptor.get.call(exports)
                                   : descriptor.value;
        var inner =
            stock && typeof stock === 'object' &&
                    typeof stock.type === 'function' && !stock.compare
                ? stock.type
                : stock;
        if (typeof inner !== 'function') return stock;
        var proto = inner.prototype;
        if (proto && proto.isReactComponent) {
          if (inner !== stock || typeof proto.render !== 'function')
            return stock;
          clock.component = dressClassClock(inner);
          diag('clock shape', true, 'class');
        } else {
          clock.component = makeClock(inner);
        }
        return clock.component;
      }
    });
    module.exports = view;
    once('clock', id);
    watchClock();
  }
  function watchErrors() {
    var utils = globalThis.ErrorUtils;
    if (shell.errorsWatched || !utils ||
        typeof utils.setGlobalHandler !== 'function')
      return;
    shell.errorsWatched = true;
    diag('ErrorUtils', true, 'setGlobalHandler');
    var wrap = function (handler) {
      if (typeof handler !== 'function' || handler.__aniketos) return handler;
      var wrapped = function (error, fatal) {
        try {
          var text = error && error.message ? error.message : String(error);
          log((fatal ? 'fatal error: ' : 'error: ') + text + ' | ' +
              String(error && error.stack).slice(0, 240));
          if (fatal) {
            var found = /found: ([^)]{0,40})/.exec(text);
            var keys = [];
            for (var k in shell.patched)
              keys.push(k.replace('AppBrowseItemAccessor.setSearchCondition',
                                  'accessor')
                            .replace('stockCaption.', 'cap.'));
            diag('fatal error', false,
                 (found ? 'child ' + found[1] : text.slice(0, 40)) +
                 '; patched: ' + keys.reverse().join(','));
          }
        } catch (e) {}
        return handler.apply(this, arguments);
      };
      wrapped.__aniketos = true;
      return wrapped;
    };
    var set = utils.setGlobalHandler;
    utils.setGlobalHandler = function (handler) {
      return set.call(this, wrap(handler));
    };
    try {
      if (typeof utils.getGlobalHandler === 'function')
        set.call(utils, wrap(utils.getGlobalHandler()));
    } catch (e) {}
  }
  function turnOff(why) {
    if (shell.off) return;
    shell.off = true;
    var ids = shell.spaceIds;
    var space = Array.isArray(ids) ? currentSpace(ids) : null;
    log('patches off: ' + why + ' (space ' + space + ')');
    for (var i = 0; Array.isArray(ids) && i < extraTabs.length; i++) {
      var at = ids.indexOf(extraTabs[i].id);
      if (at >= 0) ids.splice(at, 1);
    }
    for (var hi = 0; Array.isArray(ids) && Array.isArray(cfg.hiddenTabs) &&
                     hi < cfg.hiddenTabs.length; hi++) {
      if (ids.indexOf(cfg.hiddenTabs[hi]) < 0) ids.unshift(cfg.hiddenTabs[hi]);
    }
    if (space && typeof shell.go === 'function' &&
        (findExtraTab(space) || (Array.isArray(cfg.hiddenTabs) &&
                                 cfg.hiddenTabs.indexOf(space) >= 0))) {
      try {
        var first = Array.isArray(ids) && ids.length ? ids[0] : 'game';
        shell.space = first;
        shell.go(first);
      } catch (e) {
        log('back to first space: ' + e);
      }
    }
  }
  function renderError(error, info, fatal) {
    var text = error && error.message ? error.message : String(error);
    log((fatal ? 'render error again, patches already off: '
               : 'render error: ') + text.slice(0, 300));
    var stack = String(info && info.componentStack || '').split('\n');
    var names = [], lines = 0;
    for (var i = 0; i < stack.length && lines < 80; i++) {
      var line = stack[i].replace(/^\s+|\s+$/g, '');
      if (!line) continue;
      var name = line.replace(/^(in|at) /, '').split(' ')[0];
      if (names.length < 3 && /^[A-Z]/.test(name)) names.push(name);
      log('render stack: ' + line.slice(0, 200));
      lines++;
    }
    diag('render error', false, text.slice(0, 60) + ' in ' + names.join('<'));
  }
  function guardRoot(Root) {
    var React = shell.React;
    if (!React || typeof React.Component !== 'function' || !Root)
      return Root;
    function AniketosGuard(props) {
      React.Component.call(this, props);
      this.state = { error: null, after: false, rethrow: false, round: 0 };
    }
    var Guard = AniketosGuard;
    Guard.prototype = Object.create(React.Component.prototype);
    Guard.prototype.constructor = Guard;
    Guard.prototype.componentDidMount = function () {
      shell.rootGuard = this;
    };
    Guard.prototype.componentWillUnmount = function () {
      if (shell.rootGuard === this) shell.rootGuard = null;
    };
    Guard.getDerivedStateFromError = function (error) {
      return { error: error || new Error('render error'), after: !!shell.off };
    };
    Guard.prototype.componentDidCatch = function (error, info) {
      try {
        renderError(error, info, this.state.after);
      } catch (e) {}
      if (this.state.after) {
        this.setState({ rethrow: true });
        return;
      }
      turnOff('render error');
      this.setState(function (state) {
        return { error: null, after: false, round: state.round + 1 };
      });
    };
    Guard.prototype.render = function () {
      if (this.state.error) {
        if (this.state.rethrow) throw this.state.error;
        return null;
      }
      var props = {};
      for (var key in this.props) props[key] = this.props[key];
      props.key = 'round' + this.state.round;
      return React.createElement(Root, props);
    };
    return Guard;
  }
  function patchRegistry(o, id) {
    if (shell.patched.rootGuard || !o || typeof o !== 'object') return;
    var descriptor =
        Object.getOwnPropertyDescriptor(o, 'registerComponent');
    var run = Object.getOwnPropertyDescriptor(o, 'runApplication');
    if (!descriptor || typeof descriptor.value !== 'function' || !run ||
        typeof run.value !== 'function')
      return;
    var register = descriptor.value;
    var wrapped = function (key, provider) {
      if (typeof provider === 'function') {
        var args = Array.prototype.slice.apply(arguments);
        args[1] = function () {
          var Root = provider.apply(this, arguments);
          try {
            return shell.off ? Root : guardRoot(Root);
          } catch (e) {
            log('root guard: ' + e);
          }
          return Root;
        };
        return register.apply(this, args);
      }
      return register.apply(this, arguments);
    };
    try {
      o.registerComponent = wrapped;
    } catch (e) {}
    if (o.registerComponent === wrapped) once('rootGuard', id);
  }
  function patchModule(module, id) {
    if (shell.off) return;
    try {
      watchErrors();
      var exports = module && module.exports;
      findReact(exports, id);
      if (exports && exports.default) findReact(exports.default, id);
      findNative(exports, id);
      patchRegistry(exports, id);
      if (exports) patchRegistry(exports.default, id);
      if (exports) patchClockCache(exports.default);
      patchClock(module, id);
      patchTitles(exports, id);
      patchCardSize(exports, id);
      patchHubViewer(exports, id);
      findScene(exports, id);
      patchSpaceFocus(exports, id);
      patchIcons(exports, id);
      patchLamps(exports, id);
      patchTiles(exports, id);
      patchObject(exports, id);
      if (exports && exports.default) patchObject(exports.default, id);
    } catch (e) {
      shell.errors++;
      log('error in module ' + id + ': ' + e);
    }
  }
  if (typeof globalThis.__aniketosModules === 'function')
    globalThis.__aniketosModules(patchModule, diag);
  function summary() {
    var need = ['module system', 'React', 'react-native',
                'NativeModules.VshNMRegistryModule', 'ErrorUtils'];
    var later = ['clock element', 'clockCache', 'rootGuard'];
    if (HOME) need.push('titles', 'spaceFocus', 'hubViewer');
    else need.push('cardSize');
    if (extraTabs.length || (cfg.hiddenTabs && cfg.hiddenTabs.length)) {
      need.push('spaceIds', 'textBySpaceId', 'scene',
                'AppBrowseItemAccessor.setSearchCondition');
      later.push('accessibilityLabelsBySpaceId');
    }
    var stock = HOME ? cfg.stockCaptions : null;
    if (stock)
      for (var key in stock)
        if (stock[key] && (stock[key][0] || stock[key][1]))
          need.push('stockCaption.' + key);
    if (cfg.icon) need.push('icon');
    need.push('lamps');
    if (HOME && cfg.tileRounding >= 0) later.push('tiles');
    if (clock.cfg) need.push('clock');
    diag.summary(need, later);
  }
  setTimeout(function () {
    try {
      summary();
    } catch (e) {}
    log('alive app=' + cfg.app + ' patched=' + JSON.stringify(shell.patched) +
        ' errors=' + shell.errors + ' off=' + !!shell.off + ' modules=' +
        (globalThis.__aniketosModules
             ? globalThis.__aniketosModules.describe()
             : 'none') +
        ' clock=' +
        (clock.failed ? 'failed' : clock.told ? 'drawn' : 'stock') +
        ' spaces=' + JSON.stringify(shell.spaceIds || null));
  }, 8000);
  log('installed app=' + cfg.app);
})();)JS"
