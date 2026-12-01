import { test } from 'node:test';
import assert from 'node:assert/strict';
import { appRootUrl, parseSharePath, shareLinkUrl } from './shareLinkPath.js';

test('a share path names its code and the app base path', () => {
  assert.deepEqual(parseSharePath('/share/AQc'), {
    code: 'AQc',
    basePath: '/',
  });
  assert.deepEqual(parseSharePath('/omnisight/share/AQc/'), {
    code: 'AQc',
    basePath: '/omnisight/',
  });
  // A mangled code is still a share link, so the app refuses it out loud.
  assert.equal(parseSharePath('/share/AQ.c').code, 'AQ.c');
  for (const path of ['/', '/share', '/share/', '/share/a/b', '/sharex/AQc'])
    assert.equal(parseSharePath(path), null, path);
  assert.equal(parseSharePath(undefined), null);
});

test('the app root drops a share path and the hash, and keeps the query', () => {
  assert.equal(
    appRootUrl('https://omnisight.example/share/AQc?qa=1#v=2').href,
    'https://omnisight.example/?qa=1',
  );
  assert.equal(
    appRootUrl('http://localhost:4173/omnisight/share/AQc').href,
    'http://localhost:4173/omnisight/',
  );
  assert.equal(
    appRootUrl('https://omnisight.example/index.html#v=2&lat=1').href,
    'https://omnisight.example/',
  );
});

test('a share link sits under the app root without the sender ?lang', () => {
  assert.equal(
    shareLinkUrl('AQc', 'https://omnisight.example/?lang=ru#v=2&lat=1'),
    'https://omnisight.example/share/AQc',
  );
  assert.equal(
    shareLinkUrl(
      'AQc',
      'https://omnisight.example/omnisight/share/old?qa=1&lang=es',
    ),
    'https://omnisight.example/omnisight/share/AQc?qa=1',
  );
});
