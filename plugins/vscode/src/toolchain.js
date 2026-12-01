'use strict';

const fs = require('node:fs');
const path = require('node:path');

function findTool(tool, configured, root) {
	const extension = process.platform === 'win32' ? '.exe' : '';
	const binary = tool + extension;
	const pathEntries = (process.env.PATH ?? '').split(path.delimiter).filter(Boolean);
	const config = configured?.trim();
	const candidatePaths = [];
	const builds = [];

	if (config) {
		if (path.isAbsolute(config)) {
			candidatePaths.push(config);
		} else if (root) {
			candidatePaths.push(path.resolve(root, config));
		}
		if (path.basename(config) === config) {
			candidatePaths.push(...pathEntries.map(entry => path.resolve(entry, config)));
		}
	} else {
		if (process.platform === 'win32' && process.env.LOCALAPPDATA) {
			candidatePaths.push(path.join(process.env.LOCALAPPDATA, 'Programs', 'xlang', 'bin', binary));
		}
		candidatePaths.push(...pathEntries.map(entry => path.resolve(entry, binary)));
		if (root) {
			candidatePaths.push(path.join(root, 'install', 'bin', binary));
			for (const build of ['build', 'build/milestone', 'build/windows-installer/release']) {
				const directory = path.join(root, build, 'src', tool);
				for (const variant of ['Debug', 'Release', 'RelWithDebInfo', '']) {
					const filename = path.join(directory, variant, binary);
					try {
						const stat = fs.statSync(filename, { throwIfNoEntry: false });
						if (stat?.isFile()) {
							builds.push({ filename, stamp: stat.mtimeMs });
						}
					} catch {
						// Try the other build configurations and PATH.
					}
				}
			}
		}
		builds.sort((left, right) => right.stamp - left.stamp);
		candidatePaths.push(...builds.map(build => build.filename));
	}

	for (const candidate of candidatePaths) {
		const variants = extension && !path.extname(candidate) ? [candidate, candidate + extension] : [candidate];
		for (const filename of variants) {
			try {
				if (!fs.statSync(filename).isFile()) {
					continue;
				}
				fs.accessSync(filename, fs.constants.X_OK);
				return filename;
			} catch {
				// Continue searching for an executable.
			}
		}
	}
	throw new Error(config ?
		'Cannot find ' + tool + ' at the path configured in xlang.' + tool + 'Path: ' + config :
		'Cannot find ' + tool + '. Build or install xlang, or set xlang.' + tool + 'Path.');
}

module.exports = { findTool };
