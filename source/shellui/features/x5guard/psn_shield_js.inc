R"JS((function () {
  if (!globalThis.__x5guardPsn || globalThis.__x5guardPsnOn) return;
  globalThis.__x5guardPsnOn = true;
  var cfg = globalThis.__x5guardPsn;
  var state = { rnFound: false, patched: false };
  function log(message) {
    try { console.log('ANIKETOS x5guard psn ' + message); } catch (e) {}
  }
  var APP = cfg.app || 'app';
  var diagApp = (globalThis.__aniketosDiag || function () {
    var f = function () {};
    f.summary = f;
    return f;
  })('PsnShield');
  function diag(what, ok, detail) { diagApp(APP + ': ' + what, ok, detail); }
  function report(event, detail) {
    try { console.log('ANIKETOS:x5guard|' + event + '|' + detail); } catch (e) {}
  }
  function own(o, name) {
    try {
      var d = Object.getOwnPropertyDescriptor(o, name);
      return d && 'value' in d ? d.value : undefined;
    } catch (e) { return undefined; }
  }

  function blockedUrl(arg) {
    var url = arg && typeof arg === 'object' ? arg.url || arg.uri : arg;
    if (typeof url !== 'string') return null;
    if (url.indexOf('psaccounts:signin') === 0)
      return { event: 'signin.link', detail: 'psaccounts:signin' };
    var entry = signinEntry(url);
    if (entry && (url.indexOf('psaccounts:') === 0 ||
                  url.indexOf('pssettings:accounts') === 0))
      return { event: 'signin.link', detail: url.split(/[?:]/)[0] + ':' + entry };
    if (url.indexOf('pssmdlg:') === 0 && url.indexOf('SystemUpdater') > 0)
      return { event: 'update.link', detail: 'pssmdlg:SystemUpdaterDialog' };
    if (url.indexOf('pssettings:') === 0) {
      if (url.indexOf('system_software_update_settings') > 0)
        return { event: 'update.link',
                 detail: 'pssettings:system_software_update_settings' };
      if (url.indexOf('entry=update') > 0)
        return { event: 'update.link', detail: 'pssettings:entry=update' };
    }
    return null;
  }
  var SIGNIN_ENTRIES = ['signin', 'signindialog', 'signinutility', 'signup',
                        'quicksignup', 'sbadminsignin', 'accountlink'];
  function signinEntry(url) {
    if (typeof url !== 'string') return null;
    var m = /[?&]entry=([^&#]*)/.exec(url);
    var entry = m ? m[1]
              : url.indexOf('psaccounts:') === 0
                  ? url.substring(11).split(/[?#\/]/)[0] : '';
    return SIGNIN_ENTRIES.indexOf(entry) >= 0 ? entry : null;
  }
  function cancelSigninFlow(rn, url) {
    var entry = signinEntry(url);
    if (!entry) return false;
    var scheme = url.split(':')[0];
    var exitParam = { entry: entry, result: 'cancel', retCode: 0 };
    if (entry === 'signindialog') exitParam.backToGame = true;
    var nm = rn.NativeModules, closed = false;
    var exit = function () {
      if (closed) return;
      closed = true;
      try {
        nm.VshNMApplicationExitHandlerModule.ExitApp(JSON.stringify(exitParam));
      } catch (e) { log('exit: ' + e); }
    };
    report(entry === 'signindialog' ? 'signin.dialog' : 'signin.app', entry);
    var lm = nm && nm.VshNMLoginMgrShellUI;
    var notify = scheme === 'pssettings' ? 'NotifyInstanceClosedForShellApp'
                                         : 'NotifyInstanceClosed';
    if (scheme === 'cdlg' || scheme === 'psfm' || !lm ||
        typeof lm[notify] !== 'function') {
      setTimeout(exit, 0);
      return true;
    }
    setTimeout(function () {
      try {
        Promise.resolve(lm[notify]({ instanceClosedType: 'instanceCanceled',
                                     launchedUrl: url, exitParam: exitParam }))
            .then(exit, exit);
      } catch (e) { exit(); }
    }, 0);
    setTimeout(exit, 2000);
    return true;
  }
  var LOGIN_CALLS = ['Authenticate', 'Signin', 'BindAccount',
                     'CreateAuthenticationTicket', 'GetEasySigninCode',
                     'VerifyEasySignin', 'PfAuth'];
  function refuseLogin(lm) {
    if (!lm || lm.__x5guard) return;
    LOGIN_CALLS.forEach(function (name) {
      if (typeof lm[name] !== 'function') return;
      var refused = function () {
        report('signin.native', 'LoginMgr.' + name);
        var error = new Error('PlayStation Network blocked by x5Guard');
        error.code = '0x8041013D';
        return Promise.reject(error);
      };
      try { lm[name] = refused; } catch (e) {}
    });
    lm.__x5guard = true;
  }
  function exitApp(rn) {
    try {
      var handler = rn.NativeModules.VshNMApplicationExitHandlerModule;
      if (handler && typeof handler.ExitApp === 'function') handler.ExitApp(null);
      else rn.ExitHandler.exitApp();
    } catch (e) { log('exit: ' + e); }
  }
  function startedFor(rn, linking) {
    var url = null;
    try {
      url = linking && (linking.initialURL ||
            (typeof linking.getConstants === 'function' &&
             linking.getConstants().initialURL));
    } catch (e) {}
    if (cancelSigninFlow(rn, url)) return;
    var blocked = blockedUrl(url);
    if (!blocked) return;
    if (blocked.event === 'signin.link')
      report('signin.app', 'initialURL ' + blocked.detail);
    else if (url.indexOf('dialogName=SystemUpdaterDialog') >= 0)
      report('update.app', 'initialURL ' + blocked.detail);
    else
      return;
    setTimeout(function () { exitApp(rn); }, 0);
  }
  function blockedDialog(arg) {
    var name = arg && typeof arg === 'object' ? arg.dialogName : null;
    return typeof name === 'string' && name.indexOf('SystemUpdater') === 0
        ? { event: 'update.dialog', detail: name } : null;
  }
  function guard(target, name, blocked) {
    try {
      var original = target && target[name];
      if (typeof original !== 'function' || original.__x5guard) return;
      var wrapped = function () {
        var hit = blocked(arguments[0]);
        if (hit) {
          report(hit.event, hit.detail);
          return Promise.resolve(false);
        }
        return original.apply(this, arguments);
      };
      wrapped.__x5guard = true;
      target[name] = wrapped;
      if (target[name] !== wrapped) log(name + ' could not be replaced');
    } catch (e) { log(name + ': ' + e); }
  }
  var NATIVE = [['VshNMPsnShellUISigninUtility', ['Open']],
                ['VshNMApplicationLinkingPSModule',
                 ['OpenURL', 'OpenURLArg', 'OpenTask']],
                ['VshNMSystemModalDialogModule', ['Open']],
                ['VshNMLoginMgrShellUI', ['OpenSystemModalDialog']],
                ['VshNMLoginMgr', []],
                ['VshNMSystemUpdaterModule', []],
                ['VshNMSettingsSystem', ['CheckRnpsApps', 'UpdateRnpsApps']],
                ['VshNMApplicationExitHandlerModule', ['ExitApp']]];
  var NEED = ['VshNMPsnShellUISigninUtility', 'VshNMApplicationLinkingPSModule'];
  if (APP === 'rnps-settings') NEED.push('VshNMSettingsSystem');
  if (APP === 'rnps-system-modal-dialog' || APP === 'SystemModalDialog')
    NEED.push('VshNMSystemUpdaterModule');
  function checkNative(nm) {
    for (var i = 0; i < NATIVE.length; i++) {
      var name = NATIVE[i][0], methods = NATIVE[i][1], module = null;
      try { module = nm && nm[name]; } catch (e) {}
      var needed = NEED.indexOf(name) >= 0;
      diag('NativeModules.' + name, !!module || !needed,
           module ? '' : needed ? 'absent' : 'absent, not needed here');
      for (var j = 0; module && j < methods.length; j++)
        diag(name + '.' + methods[j], typeof module[methods[j]] === 'function',
             typeof module[methods[j]] === 'function' ? ''
                                                      : 'module there, no method');
    }
  }
  function patchNative(rn) {
    var nm = rn.NativeModules;
    try { checkNative(nm); } catch (e) {}
    var signin = nm && nm.VshNMPsnShellUISigninUtility;
    if (signin && typeof signin.Open === 'function' &&
        !signin.Open.__x5guard) {
      var open = function () {
        report('signin.utility', 'SigninUtility.Open');
        return Promise.resolve({ result: 'cancel' });
      };
      open.__x5guard = true;
      try { signin.Open = open; } catch (e) {}
      if (signin.Open !== open) log('SigninUtility.Open could not be replaced');
    }
    var linking = nm && nm.VshNMApplicationLinkingPSModule;
    guard(linking, 'OpenURL', blockedUrl);
    guard(linking, 'OpenURLArg', blockedUrl);
    guard(linking, 'OpenTask', blockedUrl);
    guard(rn.Linking, 'openURL', blockedUrl);
    guard(nm && nm.VshNMSystemModalDialogModule, 'Open', blockedDialog);
    guard(nm && nm.VshNMLoginMgrShellUI, 'OpenSystemModalDialog', blockedDialog);
    refuseLogin(nm && nm.VshNMLoginMgr);
    stopUpdater(rn, nm && nm.VshNMSystemUpdaterModule);
    stopFeatureUpdates(nm && nm.VshNMSettingsSystem);
    startedFor(rn, linking);
  }
  function stopFeatureUpdates(system) {
    if (!system || system.__x5guard) return;
    ['CheckRnpsApps', 'UpdateRnpsApps'].forEach(function (name) {
      if (typeof system[name] === 'function')
        system[name] = function () {
          report('update.feature', name);
          return Promise.resolve('notFound');
        };
    });
    system.__x5guard = true;
  }
  function stopUpdater(rn, updater) {
    if (!updater || updater.__x5guard) return;
    var closing = false;
    var gaveUp = false;
    var waiting = [];
    var giveUp = function () {
      var list = waiting;
      waiting = [];
      gaveUp = true;
      for (var i = 0; i < list.length; i++)
        try { list[i](new Error('System update blocked by x5Guard')); }
        catch (e) {}
    };
    var stop = function (name) {
      return function () {
        if (!closing) {
          closing = true;
          report('update.process', 'SystemUpdater.' + name);
          setTimeout(function () { exitApp(rn); }, 0);
          setTimeout(giveUp, 3000);
        }
        return new Promise(function (resolve, reject) {
          if (gaveUp) reject(new Error('System update blocked by x5Guard'));
          else waiting.push(reject);
        });
      };
    };
    for (var name in updater)
      if (typeof updater[name] === 'function')
        try { updater[name] = stop(name); } catch (e) {}
    updater.__x5guard = true;
  }

  var DROPPED = ['NUC249', 'NUC333', 'NUC448', 'NUC454', 'NUC294', 'Pup',
                 'NUC87', 'NUC130'];
  function useCase(type, data) {
    if (!data) return null;
    if (type === 'sendById') {
      try {
        if (typeof data.params === 'string' &&
            JSON.parse(data.params).contentType === 'Pup')
          return 'Pup';
      } catch (e) {}
      return data.useCaseId;
    }
    if (type === 'send' && typeof data.payload === 'string') {
      try { return JSON.parse(data.payload).useCaseId; } catch (e) {}
    }
    return null;
  }
  var lastDrop = { id: null, at: 0 };
  function dropped(id) {
    var now = Date.now();
    if (id !== lastDrop.id || now - lastDrop.at > 1000)
      report('notify.drop', id);
    lastDrop = { id: id, at: now };
  }
  function patchDispatcher(o) {
    if (!('Dispatcher' in o) || !('LayerMediator' in o) ||
        !('FocusModeSupport' in o))
      return;
    var dispatcher = o.Dispatcher;
    var add = dispatcher && dispatcher.addEventListener;
    if (typeof add !== 'function' || add.__x5guard) {
      if (!add) diag('Dispatcher', false, 'Dispatcher module, no addEventListener');
      return;
    }
    var wrapped = function (name, listener) {
      var args = Array.prototype.slice.apply(arguments);
      if (name === 'notification' && typeof listener === 'function') {
        args[1] = function (type, data) {
          var id = useCase(type, data);
          if (DROPPED.indexOf(id) >= 0) {
            dropped(id);
            return undefined;
          }
          return listener.apply(this, arguments);
        };
      }
      return add.apply(this, args);
    };
    wrapped.__x5guard = true;
    try { dispatcher.addEventListener = wrapped; } catch (e) {}
    log(dispatcher.addEventListener === wrapped ? 'notifications watched'
                                                : 'notifications not watched');
    diag('Dispatcher', dispatcher.addEventListener === wrapped,
         dispatcher.addEventListener === wrapped
             ? '' : 'addEventListener not replaceable');
  }
  function patchReactNative(rn) {
    if (state.patched) return;
    state.patched = true;
    try { patchNative(rn); } catch (e) { log('native: ' + e); }
    log('installed');
  }

  var checkReported = false;
  function patchUpdateChecker(o) {
    var has = own(o, 'hasUpdate');
    if (typeof has !== 'function' || has.__x5guard ||
        typeof own(o, 'doCheckSystem') !== 'function' ||
        typeof own(o, 'checkIsTestPeriod') !== 'function')
      return;
    var never = function () {
      if (!checkReported) {
        checkReported = true;
        report('update.check', 'UpdateChecker.hasUpdate');
      }
      return Promise.resolve(false);
    };
    never.__x5guard = true;
    try { o.hasUpdate = never; } catch (e) {}
    log(o.hasUpdate === never ? 'update check off' : 'update check kept');
    diag('UpdateChecker', o.hasUpdate === never,
         o.hasUpdate === never ? '' : 'hasUpdate not replaceable');
  }
  var AUTO = ['isSystemUpdateAutoDownload', 'isSystemUpdateAutoInstall',
              'isPatchAutoDownload', 'isPatchAutoInstall'];
  function keepAutoOff(list) {
    for (var i = 0; list && i < list.length; i++) {
      var entry = list[i];
      var key = entry && (entry.key || entry.registryKey);
      if (AUTO.indexOf(key) >= 0 && entry.value) {
        entry.value = false;
        report('update.auto', key);
      }
    }
  }
  function patchRegistry(o) {
    if (typeof own(o, 'getRegistry') !== 'function' ||
        typeof own(o, 'fetchRegistry') !== 'function')
      return;
    var kept = 0;
    ['setRegistry', 'saveRegistry'].forEach(function (name) {
      var write = own(o, name);
      if (typeof write !== 'function') return;
      if (write.__x5guard) {
        kept++;
        return;
      }
      var wrapped = function () {
        for (var i = 0; i < arguments.length; i++)
          if (Array.isArray(arguments[i])) keepAutoOff(arguments[i]);
        return write.apply(this, arguments);
      };
      wrapped.__x5guard = true;
      try { o[name] = wrapped; } catch (e) {}
      if (own(o, name) === wrapped) kept++;
    });
    if (kept) {
      log('automatic updates kept off');
      diag('registry module', true, 'getRegistry, fetchRegistry');
    } else {
      diag('registry module', false,
           'setRegistry/saveRegistry not replaceable');
    }
  }
  function patchConnectionStatus(o) {
    var Card = own(o, 'ConnectionStatus');
    var proto = typeof Card === 'function' && Card.prototype;
    var render = proto && proto.render;
    if (typeof render !== 'function' || render.__x5guard) return;
    var wrapped = function () {
      var card = this.defaultValue && this.defaultValue.PSN_NOT_SIGNED_IN;
      if (card) card.ctaButtonLabel = null;
      return render.apply(this, arguments);
    };
    wrapped.__x5guard = true;
    try { proto.render = wrapped; } catch (e) {}
    if (proto.render !== wrapped) {
      diag('ConnectionStatus', false, 'render not replaceable');
      return;
    }
    log('sign-in cards without button');
    diag('ConnectionStatus', true, 'class with render');
  }

  var kSign = '\u26A0\uFE0E ';
  var kName = 'x5Guard\u2122';
  var kPrefix = kSign + kName;
  var kColor = '#FFC83D';
  function paintFactory(target, name) {
    var make = own(target, name);
    if (typeof make !== 'function') return false;
    if (make.__x5guard) return true;
    var classic = name === 'createElement';
    var wrapped = function (type, props) {
      var text = classic ? arguments[2] : props && props.children;
      if (typeof text !== 'string' || text.indexOf(kPrefix) !== 0 ||
          (classic && arguments.length !== 3))
        return make.apply(this, arguments);
      try {
        var rest = text.substring(kPrefix.length);
        var args = Array.prototype.slice.call(arguments);
        if (classic) {
          args[2] = kSign;
          args.push(make(type, { style: { color: kColor } }, kName), rest);
        } else {
          var copy = {};
          for (var key in props) copy[key] = props[key];
          copy.children = [kSign, make(type, { style: { color: kColor },
                                               children: kName }, 'x5'),
                           rest];
          args[1] = copy;
        }
        return make.apply(this, args);
      } catch (e) { log('banner paint: ' + e); }
      return make.apply(this, arguments);
    };
    wrapped.__x5guard = true;
    try { target[name] = wrapped; } catch (e) { return false; }
    return target[name] === wrapped;
  }
  function patchBannerPaint(o) {
    if (!cfg.overlay) return;
    if (typeof own(o, 'jsx') === 'function' &&
        typeof own(o, 'jsxs') === 'function') {
      var jsxOk = paintFactory(o, 'jsx');
      var jsxsOk = paintFactory(o, 'jsxs');
      diag('banner paint', jsxOk && jsxsOk,
           jsxOk && jsxsOk ? 'jsx runtime' : 'jsx runtime not replaceable');
    }
    if (typeof own(o, 'createElement') === 'function' &&
        typeof own(o, 'memo') === 'function') {
      var classicOk = paintFactory(o, 'createElement');
      diag('banner paint', classicOk,
           classicOk ? 'React.createElement' : 'createElement not replaceable');
    }
  }

  function scan(o) {
    if (!o || (typeof o !== 'object' && typeof o !== 'function')) return;
    try {
      if (!state.rnFound && 'AppRegistry' in o && 'NativeModules' in o &&
          'I18nPS' in o) {
        state.rnFound = true;
        diag('react-native', true, 'AppRegistry, NativeModules, I18nPS');
        patchReactNative(o);
      }
      patchDispatcher(o);
      patchUpdateChecker(o);
      patchRegistry(o);
      patchConnectionStatus(o);
      patchBannerPaint(o);
    } catch (e) {}
  }
  if (typeof globalThis.__aniketosModules === 'function')
    globalThis.__aniketosModules(function (module) { scan(module.exports); },
                                 diagApp, APP + ': module system', 15000);
  var needed = ['react-native', 'module system',
                'VshNMPsnShellUISigninUtility.Open',
                'VshNMApplicationLinkingPSModule.OpenURL'];
  var later = [];
  if (cfg.overlay) needed.push('Dispatcher', 'banner paint');
  if (APP === 'rnps-settings') later.push('UpdateChecker', 'registry module');
  if (APP === 'rnps-control-center') later.push('ConnectionStatus');
  var named = function (list) {
    for (var n = 0; n < list.length; n++) list[n] = APP + ': ' + list[n];
    return list;
  };
  if (typeof setTimeout === 'function')
    setTimeout(function () {
      diagApp.summary(named(needed), named(later), APP + ': summary');
    }, 8000);
})();)JS"
