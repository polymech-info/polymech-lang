import { createAssert, finish, requireExe, run } from './commons.mjs';

const checks = requireExe(createAssert());
const { assert } = checks;

const payload = JSON.stringify({
  items: [
    { name: 'a.txt', path: 'dir/a.txt', size: 3, isDir: false },
    { name: 'sub', path: 'sub', type: 'dir' },
  ],
});

const listed = run(['listing', 'normalize', '--json', payload]);
assert(listed.status === 0 && listed.json?.ok === true, `normalize exits 0 (got ${listed.stdout})`);
assert(listed.json?.items?.length === 2, `normalize keeps both entries (got ${listed.stdout})`);
assert(listed.json?.items?.[0]?.name === 'a.txt' && listed.json?.items?.[0]?.size === 3,
  `normalize reads name and size (got ${listed.stdout})`);
assert(listed.json?.items?.[1]?.directory === true, `normalize marks the directory (got ${listed.stdout})`);

const found = run(['listing', 'find', '--json', payload, '--path', 'dir/a.txt']);
assert(found.status === 0 && found.json?.name === 'a.txt', `find by path (got ${found.stdout})`);

const missed = run(['listing', 'find', '--json', payload, '--path', 'missing.txt']);
assert(missed.status === 1 && missed.json?.ok === false && missed.json?.code === 'ENOENT',
  `missing file exits 1 (got ${missed.stdout})`);

const bad = run(['listing', 'normalize', '--json', '{']);
assert(bad.status === 1 && bad.json?.ok === false, `broken JSON exits 1 (got ${bad.stdout})`);

finish(checks);
