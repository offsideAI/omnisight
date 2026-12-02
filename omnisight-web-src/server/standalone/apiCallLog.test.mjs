import test from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import {
  apiCallLogEnabled,
  describeNodeRequest,
  installApiCallLog,
  projectFrames,
  redactUrl,
  relatedCalls,
  uninstallApiCallLog,
} from './api-call-log.js';
import { loadOntarioSourcesFromOpenData } from '../providers/cctv/sources.js';

const SECRET = 'sk-test-0123456789abcdef';

/**
 * Run `body` with the log installed over a fake fetch, capturing every line
 * the console prints. Restores fetch and the console afterwards.
 */
async function withLog(fakeFetch, body) {
  const realFetch = globalThis.fetch;
  const real = { log: console.log, warn: console.warn };
  const lines = [];
  console.log = (...args) => lines.push(args.join(' '));
  console.warn = (...args) => lines.push(args.join(' '));
  if (fakeFetch) globalThis.fetch = fakeFetch;
  const saved = process.env.ONTARIO_511_API_KEY;
  try {
    installApiCallLog({ OMNISIGHT_LOG_API_CALLS: '1' });
    await body(lines);
  } finally {
    uninstallApiCallLog();
    globalThis.fetch = realFetch;
    console.log = real.log;
    console.warn = real.warn;
    if (saved === undefined) delete process.env.ONTARIO_511_API_KEY;
    else process.env.ONTARIO_511_API_KEY = saved;
  }
  return lines;
}

test('the flag accepts the usual truthy spellings and nothing else', () => {
  for (const on of ['1', 'true', 'YES', ' on ']) {
    assert.equal(apiCallLogEnabled(on), true, on);
  }
  for (const off of [undefined, '', '0', 'false', 'off', 'verbose']) {
    assert.equal(apiCallLogEnabled(off), false, String(off));
  }
});

test('redactUrl names a configured key and hides other credentials', () => {
  const env = { ONTARIO_511_API_KEY: SECRET, PORT: '4173' };
  assert.equal(
    redactUrl(
      `https://511on.ca/api/v2/get/cameras?key=${SECRET}&format=json`,
      env,
    ),
    'https://511on.ca/api/v2/get/cameras?key=<ONTARIO_511_API_KEY>&format=json',
  );
  assert.equal(
    redactUrl('https://example.test/x?access_token=abc123&lat=1.5', env),
    'https://example.test/x?access_token=<redacted>&lat=1.5',
  );
  // Some providers carry the key in the path, or percent-encoded.
  assert.equal(
    redactUrl(`https://firms.test/api/area/csv/${SECRET}/VIIRS/world/1`, {
      FIRMS_MAP_KEY: SECRET,
    }),
    'https://firms.test/api/area/csv/<FIRMS_MAP_KEY>/VIIRS/world/1',
  );
  const encoded = 'pa ss/word+1234';
  assert.equal(
    redactUrl(`https://example.test/${encodeURIComponent(encoded)}/data`, {
      SOME_PASSWORD: encoded,
    }),
    'https://example.test/<SOME_PASSWORD>/data',
  );
  assert.equal(
    redactUrl('https://user:hunter2hunter2@example.test/feed', {}),
    'https://<redacted>@example.test/feed',
  );
});

test('redactUrl never prints a configured secret, whatever the shape', () => {
  const env = { OPENAI_API_KEY: SECRET };
  for (const url of [
    `https://a.test/?q=${SECRET}`,
    `https://a.test/${SECRET}`,
    `not a url ${SECRET}`,
    `https://${SECRET}@a.test/`,
  ]) {
    assert.equal(redactUrl(url, env).includes(SECRET), false, url);
  }
});

test('redactUrl shortens a very long URL', () => {
  const out = redactUrl(`https://a.test/?ids=${'9'.repeat(2000)}`, {});
  assert.ok(out.length < 500);
  assert.match(out, /chars\)$/);
});

test('projectFrames keeps project and Vite-bundle frames only', () => {
  const root = new URL('../../', import.meta.url).href;
  const frames = projectFrames(
    [
      'Error',
      `    at loadOntario [as load] (${root}server/providers/cctv/sources.js:612:18)`,
      '    at process.processTicksAndRejections (node:internal/process/task_queues:103:5)',
      `    at async Promise.all (index 3)`,
      `    at lib (${root}node_modules/vite/dist/node/chunk.js:10:1)`,
      `    at console.annotatedConsole (${root}node_modules/.vite-temp/vite.config.js.timestamp-1-ab.mjs:50:3)`,
      `    at async loadAll (${root}node_modules/.vite-temp/vite.config.js.timestamp-1-ab.mjs:90:3)`,
      `    at ${root}server/providers/cctv/catalog.js:20:9`,
      '    at other (/somewhere/else/file.js:1:1)',
    ].join('\n'),
  );
  assert.deepEqual(frames, [
    { fn: 'loadOntario', where: 'server/providers/cctv/sources.js:612' },
    { fn: 'loadAll', where: null },
    { fn: null, where: 'server/providers/cctv/catalog.js:20' },
  ]);
});

test('relatedCalls matches the printing function only, within the window', () => {
  const now = 1_000_000;
  const calls = [
    { startedAt: now - 5_000, fns: new Set(['loadA', 'loadAll']) },
    { startedAt: now - 4_000, fns: new Set(['loadB', 'loadAll']) },
    { startedAt: now - 120_000, fns: new Set(['loadC', 'loadAll']) },
  ];
  assert.deepEqual(
    relatedCalls([{ fn: 'loadB' }, { fn: 'loadAll' }], calls, now),
    [calls[1]],
  );
  // A provider that made no call must not inherit its siblings' calls
  // through the loader that runs them all.
  assert.deepEqual(
    relatedCalls([{ fn: 'loadSkipped' }, { fn: 'loadAll' }], calls, now),
    [],
  );
  // Too old to explain a line printed now.
  assert.deepEqual(relatedCalls([{ fn: 'loadC' }], calls, now), []);
  // An anonymous printer cannot be attributed at all.
  assert.equal(
    relatedCalls([{ fn: null }, { fn: 'loadAll' }], calls, now),
    null,
  );
});

test('describeNodeRequest reads every request() argument shape', () => {
  assert.deepEqual(
    describeNodeRequest('https:', ['https://a.test/x?y=1', { method: 'post' }]),
    { url: 'https://a.test/x?y=1', method: 'POST', headers: undefined },
  );
  assert.deepEqual(
    describeNodeRequest('https:', [
      { hostname: 'a.test', port: 8443, path: '/p', headers: { a: '1' } },
    ]),
    { url: 'https://a.test:8443/p', method: 'GET', headers: { a: '1' } },
  );
  assert.equal(
    describeNodeRequest('http:', [new URL('http://b.test/q')]).url,
    'http://b.test/q',
  );
});

test('nothing is wrapped while the flag is off', () => {
  const before = {
    fetch: globalThis.fetch,
    request: http.request,
    warn: console.warn,
  };
  assert.equal(installApiCallLog({}), false);
  assert.equal(globalThis.fetch, before.fetch);
  assert.equal(http.request, before.request);
  assert.equal(console.warn, before.warn);
});

test('a skipped provider says that no API call was made', async () => {
  let fetched = 0;
  const lines = await withLog(
    async () => {
      fetched += 1;
      return new Response('[]');
    },
    async () => {
      assert.deepEqual(await loadOntarioSourcesFromOpenData({}, {}), []);
    },
  );
  assert.equal(fetched, 0);
  const skip = lines.findIndex((line) =>
    line.includes('Ontario 511 cameras skipped'),
  );
  assert.notEqual(skip, -1, lines.join('\n'));
  assert.match(
    lines[skip + 1],
    /↳ no API call was made by loadOntarioSourcesFromOpenData \(server\/providers\/cctv\/sources\.js:\d+\)/,
  );
});

test('a provider call is logged with its key redacted and tied to its log line', async () => {
  const seen = [];
  const lines = await withLog(
    async (url) => {
      seen.push(String(url));
      return new Response('nope', { status: 403, statusText: 'Forbidden' });
    },
    async () => {
      process.env.ONTARIO_511_API_KEY = SECRET;
      await loadOntarioSourcesFromOpenData({}, { ONTARIO_511_API_KEY: SECRET });
    },
  );
  assert.equal(seen.length, 1);
  assert.ok(seen[0].includes(SECRET), 'the real request still carries the key');
  const text = lines.join('\n');
  assert.equal(text.includes(SECRET), false, text);
  const call = lines.find((line) => line.startsWith('[api-call] GET'));
  assert.match(
    call,
    /^\[api-call\] GET https:\/\/511on\.ca\/\S+key=<ONTARIO_511_API_KEY>\S* -> 403 Forbidden \(\d+ ms\) · from loadOntarioSourcesFromOpenData \(server\/providers\/cctv\/sources\.js:\d+\)$/,
  );
  // The provider's own failure line lists the call that caused it.
  const failure = lines.findIndex((line) => line.startsWith('[CCTV]'));
  assert.notEqual(failure, -1, text);
  assert.match(
    lines[failure + 1],
    /↳ GET https:\/\/511on\.ca\/\S+ -> 403 Forbidden/,
  );
});

test('node:http requests and transport failures are logged', async () => {
  const server = http.createServer((req, res) => {
    res.writeHead(200, { 'content-length': '2' });
    res.end('ok');
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const { port } = server.address();
  // A port nothing listens on: bound, read, then released.
  const closed = http.createServer();
  await new Promise((resolve) => closed.listen(0, '127.0.0.1', resolve));
  const deadPort = closed.address().port;
  await new Promise((resolve) => closed.close(resolve));
  try {
    const lines = await withLog(null, async () => {
      await new Promise((resolve, reject) => {
        http
          .get(`http://127.0.0.1:${port}/feed?token=abcdef`, (res) => {
            res.resume();
            res.on('end', resolve);
          })
          .on('error', reject);
      });
      await assert.rejects(fetch(`http://127.0.0.1:${deadPort}/unreachable`));
    });
    assert.ok(
      lines.some((line) =>
        line.startsWith(
          `[api-call] GET http://127.0.0.1:${port}/feed?token=<redacted> -> 200 OK (`,
        ),
      ),
      lines.join('\n'),
    );
    assert.ok(
      lines.some((line) =>
        line.startsWith(
          `[api-call] GET http://127.0.0.1:${deadPort}/unreachable -> failed: fetch failed (ECONNREFUSED)`,
        ),
      ),
      lines.join('\n'),
    );
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
});
