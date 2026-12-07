const fs = require('node:fs');
const path = require('node:path');
const esbuild = require('esbuild');
const root = path.resolve(__dirname, '..');
fs.mkdirSync(path.join(root, 'dist'), { recursive: true });
fs.mkdirSync(path.join(root, 'stdlib/std'), { recursive: true });
// Internal target declarations are dependencies of the public Less modules.
fs.cpSync(path.resolve(root, '../../library/std'), path.join(root, 'stdlib/std'), { recursive: true });
const packages = new Map();
for (const entry of ['extension', 'server']) {
  const result = esbuild.buildSync({ entryPoints: [path.join(root, 'src', `${entry}.cjs`)], outfile: path.join(root, 'dist', `${entry}.cjs`), bundle: true, platform: 'node', target: 'node20', format: 'cjs', external: ['vscode'], logLevel: 'info', metafile: true });
  for (const input of Object.keys(result.metafile.inputs)) {
    if (!input.includes('node_modules')) continue;
    let folder = path.dirname(path.resolve(input));
    while (folder !== path.dirname(folder) && !fs.existsSync(path.join(folder, 'package.json'))) folder = path.dirname(folder);
    if (!fs.existsSync(path.join(folder, 'package.json'))) continue;
    const info = JSON.parse(fs.readFileSync(path.join(folder, 'package.json'), 'utf8'));
    if (packages.has(info.name)) continue;
    const licenses = fs.readdirSync(folder).filter(name => /^(LICENSE|LICENCE|COPYING)(\..*)?$/i.test(name));
    packages.set(info.name, `${info.name} ${info.version} (${info.license || 'see license'})\n${licenses.map(name => fs.readFileSync(path.join(folder, name), 'utf8')).join('\n')}`);
  }
}
fs.writeFileSync(path.join(root, 'THIRD_PARTY_NOTICES.txt'), [...packages.values()].join('\n\n' + '='.repeat(72) + '\n\n'));

fs.appendFileSync(path.join(root, 'THIRD_PARTY_NOTICES.txt'), '\n\n' + fs.readFileSync(path.resolve(root, '../../THIRD_PARTY_NOTICES.md'), 'utf8'));
