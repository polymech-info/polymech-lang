import { createAssert, finish, requireExe, run } from './commons.mjs';

requireExe();
const checks = createAssert();

const bare = run([]);
checks.assert(bare.status === 2, 'missing subcommand exits 2');

const missingFile = run(['parse']);
checks.assert(missingFile.status === 2, 'missing file exits 2');

const help = run(['-h']);
checks.assert(help.status === 0, 'help exits 0');

finish(checks);
