import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const workspace = fileURLToPath(new URL('.', import.meta.url));
const root = resolve(process.env.CYDOC_ROOT || resolve(workspace, '../../CyDoc'));
const read = path => readFileSync(path, 'utf8').replaceAll('\r\n', '\n').trim();
const pkg = JSON.parse(read(resolve(root, 'package.json')));
if (pkg.name !== 'cydoc' || pkg.version !== '0.2.0') {
  throw new Error('CYDOC_ROOT must point to a built CyDoc 0.2.0 checkout.');
}
if (read(resolve(root, 'LICENSE')) !== read(resolve(workspace, 'assets/LICENSE-CyDoc.txt'))) {
  throw new Error('Check the bundled CyDoc license before building.');
}
const config = resolve(workspace, 'cydoc.config.json');
const { version } = JSON.parse(read(config));
if (!read(resolve(workspace, '../CMakeLists.txt')).includes(`project(CyAL VERSION ${version} `)) {
  throw new Error('Update the manual version to match CyAL.');
}
const command = process.argv[2] ?? 'build';
if (!['build', 'check'].includes(command)) throw new Error('Expected build or check.');
execFileSync(process.execPath, [resolve(root, 'tools/cli.mjs'), command, config], {
  cwd: workspace, stdio: 'inherit'
});
