/**
 * Opt-in log of every outbound API call the local server makes.
 *
 * Set OMNISIGHT_LOG_API_CALLS=1 (in the shell or .env) and the server prints
 * one line per upstream request — method, URL, status, duration and the
 * function that made it — and annotates each of its own log lines with the
 * calls behind it:
 *
 *   [api-call] GET https://511on.ca/api/v2/get/cameras?key=<ONTARIO_511_API_KEY> -> 200 OK (412 ms, 1.9 MB) · from loadOntarioSourcesFromOpenData
 *   [CCTV] Ontario 511 cameras skipped: the 511on.ca API needs a free developer key (set ONTARIO_511_API_KEY)
 *       ↳ no API call was made by loadOntarioSourcesFromOpenData
 *
 * It works by wrapping `fetch`, `http.request`/`http.get` and their `https`
 * twins, which is every transport the providers use for request/response
 * traffic. WebSocket feeds (AIS vessels, ISS telemetry, realtime voice) are
 * not covered. Secrets never reach the log: credential-looking query
 * parameters, URL userinfo, and any configured key that appears anywhere in
 * the URL are replaced before printing; headers and bodies are never printed.
 *
 * Off by default, and when off nothing is wrapped.
 */
import http from 'node:http';
import https from 'node:https';
import { fileURLToPath } from 'node:url';

const STATE = Symbol.for('omnisight.standalone.apiCallLog');
const SELF_PATH = fileURLToPath(import.meta.url);
const PROJECT_ROOT = fileURLToPath(new URL('../../', import.meta.url));

/** Calls kept for matching against later log lines. */
const HISTORY_LIMIT = 400;
/** A log line is explained by calls that started at most this long before it. */
const RELATED_WINDOW_MS = 60_000;
/** Calls listed under one log line before the rest are summarised. */
const RELATED_LIMIT = 4;
const URL_DISPLAY_LIMIT = 400;
const STACK_DEPTH = 40;

const SENSITIVE_PARAM =
  /key|token|secret|signature|^sig$|passw|auth|cert|credential|session/i;
const SENSITIVE_ENV_NAME =
  /KEY|TOKEN|SECRET|PASSWORD|CERTIFICATE|CREDENTIAL|CLIENT_ID/;
const AUTH_HEADER =
  /^(authorization|proxy-authorization|x-api-key|api-key|x-goog-api-key|ocp-apim-subscription-key|xi-api-key)$/i;
const MIN_SECRET_LENGTH = 8;
/** This module's own functions: never the caller of anything. */
const OWN_FUNCTIONS = new Set([
  'begin',
  'finish',
  'loggedFetch',
  'loggedRequest',
  'annotatedConsole',
  'captureStack',
]);

/**
 * Whether the flag value turns the log on.
 * @param {unknown} value Raw OMNISIGHT_LOG_API_CALLS value.
 * @returns {boolean} True for 1/true/yes/on (any case).
 */
export function apiCallLogEnabled(value) {
  return /^(1|true|yes|on)$/i.test(String(value ?? '').trim());
}

/**
 * Configured secrets worth scrubbing from a URL, longest first so a key that
 * contains another is replaced whole.
 * @param {Record<string, string|undefined>} env Environment to read.
 * @returns {Array<{name: string, value: string}>} Secret names and values.
 */
function secretsFromEnv(env) {
  const secrets = [];
  for (const [name, raw] of Object.entries(env ?? {})) {
    if (!SENSITIVE_ENV_NAME.test(name)) continue;
    const value = String(raw ?? '').trim();
    if (value.length < MIN_SECRET_LENGTH) continue;
    secrets.push({ name, value });
  }
  return secrets.sort((a, b) => b.value.length - a.value.length);
}

/**
 * A URL safe to print: no userinfo, no credential query values, and no
 * configured secret anywhere in it (some providers carry the key in the path).
 * A value that is a configured key is shown as the key's name, e.g.
 * `<ONTARIO_511_API_KEY>`; any other credential-looking value as `<redacted>`.
 * @param {string|URL} input The URL about to be requested.
 * @param {Record<string, string|undefined>} [env] Environment holding the keys.
 * @returns {string} The redacted URL, shortened if very long.
 */
export function redactUrl(input, env = process.env) {
  const secrets = secretsFromEnv(env);
  const named = new Map(secrets.map((secret) => [secret.value, secret.name]));
  let text = String(input ?? '');
  try {
    const url = new URL(text);
    const auth = url.username || url.password ? '<redacted>@' : '';
    const params = [];
    for (const [name, value] of url.searchParams) {
      if (named.has(value)) params.push(`${name}=<${named.get(value)}>`);
      else if (SENSITIVE_PARAM.test(name)) params.push(`${name}=<redacted>`);
      else params.push(`${name}=${value}`);
    }
    const query = params.length ? `?${params.join('&')}` : '';
    text = `${url.protocol}//${auth}${url.host}${url.pathname}${query}`;
  } catch {
    /* not an absolute URL; still scrub configured secrets below */
  }
  for (const { name, value } of secrets) {
    for (const form of new Set([value, encodeURIComponent(value)])) {
      text = text.split(form).join(`<${name}>`);
    }
  }
  if (text.length > URL_DISPLAY_LIMIT) {
    text = `${text.slice(0, URL_DISPLAY_LIMIT)}… (+${text.length - URL_DISPLAY_LIMIT} chars)`;
  }
  return text;
}

/**
 * Project frames of a stack trace, innermost first. Vite bundles the config
 * and everything it imports into one temporary module, so a frame's file is
 * often that bundle: the function name is the dependable part.
 * @param {string} stack An Error stack.
 * @returns {Array<{fn: string|null, where: string|null}>} Frames in this project.
 */
export function projectFrames(stack) {
  const frames = [];
  for (const line of String(stack ?? '').split('\n')) {
    const match =
      /^\s*at (?:async )?(?:(.+?) \()?((?:file:\/\/)?[^()]+?):(\d+):\d+\)?$/.exec(
        line,
      );
    if (!match) continue;
    const [, rawName, rawFile, lineNumber] = match;
    let file = rawFile;
    if (file.startsWith('file://')) {
      try {
        file = fileURLToPath(file);
      } catch {
        continue;
      }
    }
    if (file.startsWith('node:') || file === SELF_PATH) continue;
    const viteBundle = file.includes('.timestamp-');
    if (file.includes('/node_modules/') && !viteBundle) continue;
    if (!viteBundle && !file.startsWith(PROJECT_ROOT)) continue;
    let fn = rawName ? rawName.replace(/^(?:Object|Module)\./, '') : null;
    if (fn) fn = fn.replace(/ \[as [^\]]+\]$/, '');
    if (fn && /^(<anonymous>|new )/.test(fn)) fn = null;
    // The bundle holds this module too; `console.annotatedConsole` is ours.
    if (viteBundle && fn && OWN_FUNCTIONS.has(fn.split('.').pop())) continue;
    frames.push({
      fn,
      where: viteBundle
        ? null
        : `${file.slice(PROJECT_ROOT.length)}:${lineNumber}`,
    });
  }
  return frames;
}

/** @returns {string} The current stack, deep enough to cross async hops. */
function captureStack() {
  const previous = Error.stackTraceLimit;
  Error.stackTraceLimit = STACK_DEPTH;
  const holder = {};
  Error.captureStackTrace(holder, captureStack);
  Error.stackTraceLimit = previous;
  return holder.stack;
}

/**
 * A frame's display label.
 * @param {{fn: string|null, where: string|null}|undefined} frame Stack frame.
 * @returns {string} "fn (file:line)", whichever parts are known.
 */
function frameLabel(frame) {
  if (!frame) return 'unknown caller';
  if (frame.fn && frame.where) return `${frame.fn} (${frame.where})`;
  return frame.fn ?? frame.where ?? 'an anonymous function';
}

/**
 * Human-readable byte count.
 * @param {number} bytes Size in bytes.
 * @returns {string} e.g. "1.9 MB".
 */
function formatBytes(bytes) {
  if (bytes < 1024) return `${bytes} B`;
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} kB`;
  return `${(bytes / (1024 * 1024)).toFixed(1)} MB`;
}

/**
 * One finished or pending call as text, without the "[api-call]" prefix.
 * @param {object} call A record from the history.
 * @returns {string} "GET url -> 200 OK (412 ms, 1.9 MB)".
 */
export function describeCall(call) {
  let outcome = 'in flight';
  if (call.error) outcome = `failed: ${call.error}`;
  else if (call.status !== undefined) {
    outcome = `${call.status}${call.statusText ? ` ${call.statusText}` : ''}`;
  }
  const details = [];
  if (call.durationMs !== undefined) details.push(`${call.durationMs} ms`);
  if (Number.isFinite(call.bytes)) details.push(formatBytes(call.bytes));
  if (call.authHeader) details.push(`key sent in ${call.authHeader} header`);
  const tail = details.length ? ` (${details.join(', ')})` : '';
  return `${call.method} ${call.url} -> ${outcome}${tail}`;
}

/**
 * Calls that explain a log line: recent ones whose stack passed through the
 * function that printed it. Only that innermost function counts — an outer
 * one (a loader that runs every provider at once) would claim its siblings'
 * calls.
 * @param {Array<{fn: string|null}>} logFrames Frames of the log line.
 * @param {Array<object>} calls Call history, oldest first.
 * @param {number} now Current time in ms.
 * @returns {Array<object>|null} Matching calls, or null when the line came
 *   from an anonymous function and cannot be attributed.
 */
export function relatedCalls(logFrames, calls, now) {
  const fn = logFrames[0]?.fn;
  if (!fn) return null;
  return calls.filter(
    (call) => now - call.startedAt <= RELATED_WINDOW_MS && call.fns.has(fn),
  );
}

/**
 * Name of the first credential-bearing header, if any.
 * @param {unknown} headers Headers, a plain object, or an entries array.
 * @returns {string|undefined} Header name; its value is never read.
 */
function authHeaderName(headers) {
  if (!headers) return undefined;
  let names = [];
  if (typeof headers.keys === 'function') names = [...headers.keys()];
  else if (Array.isArray(headers)) names = headers.map((entry) => entry?.[0]);
  else if (typeof headers === 'object') names = Object.keys(headers);
  return names.find((name) => AUTH_HEADER.test(String(name)));
}

/**
 * The URL a node:http(s) request targets.
 * @param {string} defaultProtocol "http:" or "https:".
 * @param {Array<unknown>} args Arguments given to request()/get().
 * @returns {{url: string, method: string, headers: unknown}} Request summary.
 */
export function describeNodeRequest(defaultProtocol, args) {
  const [first, second] = args;
  const options =
    typeof first === 'string' || first instanceof URL
      ? typeof second === 'object' && second !== null
        ? second
        : {}
      : (first ?? {});
  let url;
  if (typeof first === 'string' || first instanceof URL) {
    url = String(first);
  } else {
    const protocol = options.protocol || defaultProtocol;
    const host = options.hostname || options.host || 'localhost';
    const port = options.port ? `:${options.port}` : '';
    url = `${protocol}//${host}${port}${options.path || '/'}`;
  }
  return {
    url,
    method: String(options.method || 'GET').toUpperCase(),
    headers: options.headers,
  };
}

/**
 * Start recording one call.
 * @param {object} state Shared log state.
 * @param {{method: string, url: string, headers?: unknown}} request The request.
 * @returns {object} The call record, to pass to `finish`.
 */
function begin(state, { method, url, headers }) {
  const frames = projectFrames(captureStack());
  const call = {
    method,
    url: redactUrl(url, process.env),
    authHeader: authHeaderName(headers),
    startedAt: Date.now(),
    caller: frames.find((frame) => frame.fn) ?? frames[0],
    fns: new Set(frames.map((f) => f.fn).filter(Boolean)),
  };
  state.calls.push(call);
  if (state.calls.length > HISTORY_LIMIT) state.calls.shift();
  return call;
}

/**
 * Record a call's outcome and print its line.
 * @param {object} state Shared log state.
 * @param {object} call Record from `begin`.
 * @param {{status?: number, statusText?: string, bytes?: number, error?: string}} outcome Result.
 */
function finish(state, call, outcome) {
  if (call.durationMs !== undefined) return;
  Object.assign(call, outcome);
  call.durationMs = Date.now() - call.startedAt;
  state.print(
    `[api-call] ${describeCall(call)} · from ${frameLabel(call.caller)}`,
  );
}

/**
 * Wrap a fetch implementation so each call is recorded.
 * @param {object} state Shared log state.
 * @param {Function} original The real fetch.
 * @returns {Function} A fetch that logs when the state is enabled.
 */
function wrapFetch(state, original) {
  return function loggedFetch(input, init) {
    if (!state.enabled) return original.call(this, input, init);
    const isRequest = typeof input === 'object' && input && 'url' in input;
    const call = begin(state, {
      method: String(
        init?.method || (isRequest && input.method) || 'GET',
      ).toUpperCase(),
      url: isRequest ? input.url : String(input),
      headers: init?.headers ?? (isRequest ? input.headers : undefined),
    });
    let pending;
    try {
      pending = original.call(this, input, init);
    } catch (error) {
      finish(state, call, { error: error?.message ?? String(error) });
      throw error;
    }
    return pending.then(
      (response) => {
        const length = Number(response.headers?.get?.('content-length'));
        finish(state, call, {
          status: response.status,
          statusText: response.statusText,
          bytes: length > 0 ? length : undefined,
        });
        return response;
      },
      (error) => {
        const cause = error?.cause?.code || error?.cause?.message;
        finish(state, call, {
          error: `${error?.message ?? String(error)}${cause ? ` (${cause})` : ''}`,
        });
        throw error;
      },
    );
  };
}

/**
 * Wrap node:http(s) request()/get() so each call is recorded.
 * @param {object} state Shared log state.
 * @param {Function} original The real request or get.
 * @param {string} protocol "http:" or "https:".
 * @returns {Function} A wrapper that logs when the state is enabled.
 */
function wrapNodeRequest(state, original, protocol) {
  return function loggedRequest(...args) {
    const request = original.apply(this, args);
    if (!state.enabled) return request;
    const call = begin(state, describeNodeRequest(protocol, args));
    request.once('response', (response) => {
      const length = Number(response.headers?.['content-length']);
      finish(state, call, {
        status: response.statusCode,
        statusText: response.statusMessage,
        bytes: length > 0 ? length : undefined,
      });
    });
    request.once('error', (error) => {
      finish(state, call, { error: error?.code || error?.message });
    });
    return request;
  };
}

/**
 * Wrap a console method so the server's own lines list the calls behind them.
 * Lines printed by Vite or a dependency pass through untouched.
 * @param {object} state Shared log state.
 * @param {Function} original The real console method.
 * @returns {Function} The annotating wrapper.
 */
function wrapConsole(state, original) {
  return function annotatedConsole(...args) {
    original.apply(this, args);
    if (!state.enabled || state.printing) return;
    const frames = projectFrames(captureStack());
    if (!frames.length) return;
    const calls = relatedCalls(frames, state.calls, Date.now());
    if (!calls) return;
    state.printing = true;
    try {
      if (!calls.length) {
        original.call(
          this,
          `    ↳ no API call was made by ${frameLabel(frames[0])}`,
        );
        return;
      }
      const shown = calls.slice(-RELATED_LIMIT);
      if (calls.length > shown.length) {
        original.call(
          this,
          `    ↳ ${calls.length} API calls by ${frames[0].fn} in the last minute; the latest ${shown.length}:`,
        );
      }
      for (const call of shown) {
        original.call(this, `    ↳ ${describeCall(call)}`);
      }
    } finally {
      state.printing = false;
    }
  };
}

/**
 * Turn the API call log on or off for this process. Safe to call on every
 * config load: the wrappers are installed once and then only switched.
 * @param {Record<string, string|undefined>} [env] Environment holding the flag.
 * @returns {boolean} Whether the log is now on.
 */
export function installApiCallLog(env = process.env) {
  const enabled = apiCallLogEnabled(env.OMNISIGHT_LOG_API_CALLS);
  let state = globalThis[STATE];
  if (!state) {
    if (!enabled) return false;
    const log = console.log;
    state = {
      enabled: false,
      printing: false,
      calls: [],
      originals: {
        fetch: globalThis.fetch,
        httpRequest: http.request,
        httpGet: http.get,
        httpsRequest: https.request,
        httpsGet: https.get,
        console: {},
      },
      print(line) {
        state.printing = true;
        try {
          log.call(console, line);
        } finally {
          state.printing = false;
        }
      },
    };
    globalThis.fetch = wrapFetch(state, state.originals.fetch);
    http.request = wrapNodeRequest(state, state.originals.httpRequest, 'http:');
    http.get = wrapNodeRequest(state, state.originals.httpGet, 'http:');
    https.request = wrapNodeRequest(
      state,
      state.originals.httpsRequest,
      'https:',
    );
    https.get = wrapNodeRequest(state, state.originals.httpsGet, 'https:');
    for (const level of ['log', 'info', 'warn', 'error']) {
      state.originals.console[level] = console[level];
      console[level] = wrapConsole(state, console[level]);
    }
    globalThis[STATE] = state;
  }
  if (enabled && !state.enabled) {
    state.print(
      '[api-call] logging every outbound API call (OMNISIGHT_LOG_API_CALLS); keys are redacted',
    );
  }
  state.enabled = enabled;
  return enabled;
}

/** Remove the wrappers and forget the history. For tests. */
export function uninstallApiCallLog() {
  const state = globalThis[STATE];
  if (!state) return;
  globalThis.fetch = state.originals.fetch;
  http.request = state.originals.httpRequest;
  http.get = state.originals.httpGet;
  https.request = state.originals.httpsRequest;
  https.get = state.originals.httpsGet;
  for (const [level, original] of Object.entries(state.originals.console)) {
    console[level] = original;
  }
  delete globalThis[STATE];
}
