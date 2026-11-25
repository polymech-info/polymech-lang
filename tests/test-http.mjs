import { createAssert, finish, requireExe, run } from './commons.mjs';

const checks = requireExe(createAssert());
const { assert } = checks;

function value(args, expected, label) {
  const r = run(args);
  assert(r.status === 0 && r.json?.ok === true && r.json?.value === expected,
    `${label} (got ${r.stdout} ${r.stderr})`);
}

value(['encode', 'segment', 'a b'], 'a%20b', 'segment encodes space');
value(['encode', 'segment', 'a/b'], 'a%2Fb', 'segment encodes slash');
value(['encode', 'vfs', '\\a b/c'], 'a%20b/c', 'vfs path keeps slashes');
value(['encode', 'vfs', '/a/b'], 'a/b', 'vfs path strips a leading slash');
value(['query', '/api', '--key', 'q', '--value', 'a b'], '/api?q=a%20b', 'query appends an encoded value');
value(['query', '/api?x=1', '--key', 'q', '--value', 'a'], '/api?x=1&q=a', 'query uses & after ?');
value(['query', '/api', '--key', 'q', '--value', ''], '/api', 'empty query value is skipped');
value(['trim-slash', 'https://example.test/'], 'https://example.test', 'trim one trailing slash');
value(['trim-slash', 'https://example.test\\\\'], 'https://example.test', 'trim trailing backslashes');

finish(checks);
