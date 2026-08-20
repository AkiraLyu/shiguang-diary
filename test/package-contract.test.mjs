import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

const ROOT = dirname(dirname(fileURLToPath(import.meta.url)));

test('Arch package uses system Electron with the Wayland background-effect bridge', async () => {
  const [pkgbuild, launcher, desktop, manifestText, blurSource, blurProtocol] = await Promise.all([
    readFile(join(ROOT, 'PKGBUILD'), 'utf8'),
    readFile(join(ROOT, 'packaging', 'shiguang-diary'), 'utf8'),
    readFile(join(ROOT, 'packaging', 'dev.local.shiguang.diary.desktop'), 'utf8'),
    readFile(join(ROOT, 'package.json'), 'utf8'),
    readFile(join(ROOT, 'native', 'linux-wayland-blur', 'wayland-blur.c'), 'utf8'),
    readFile(join(ROOT, 'native', 'linux-wayland-blur', 'protocols', 'ext-background-effect-v1.xml'), 'utf8')
  ]);
  const manifest = JSON.parse(manifestText);

  assert.match(pkgbuild, /depends=\([^\n]*'electron>=43'/);
  assert.match(pkgbuild, /usr\/lib\/\$pkgname/);
  assert.doesNotMatch(pkgbuild, /electron-builder|AppImage/);
  assert.doesNotMatch(pkgbuild, /^\s*(?:cp|install).*node_modules/m);
  assert.match(pkgbuild, /native\/linux-wayland-blur\/build\.sh/);
  assert.match(pkgbuild, /libshiguang-wayland-blur\.so/);
  assert.match(pkgbuild, /LICENSE\.open-orpheus/);
  assert.match(launcher, /exec \/usr\/bin\/electron .*\/usr\/lib\/shiguang-diary/);
  assert.match(launcher, /XDG_SESSION_TYPE:-.*wayland/);
  assert.match(launcher, /blur_library=.*libshiguang-wayland-blur\.so/);
  assert.match(launcher, /LD_PRELOAD=.*\$blur_library/);
  assert.match(launcher, /SHIGUANG_DISABLE_WAYLAND_BLUR/);
  assert.match(desktop, /^Exec=shiguang-diary$/m);
  assert.match(manifest.scripts['build:arch'], /generate-icon\.mjs && makepkg --force --cleanbuild/);
  assert.equal(manifest.scripts.build, 'node scripts/build-platform.mjs');
  assert.match(blurSource, /EXT_BACKGROUND_EFFECT_INTERFACE/);
  assert.match(blurSource, /EXT_SURFACE_SET_BLUR_REGION/);
  assert.match(blurSource, /WL_SURFACE_COMMIT/);
  assert.match(blurProtocol, /interface name="ext_background_effect_manager_v1" version="1"/);
  assert.match(blurProtocol, /entry name="blur" value="1"/);
});

test('Windows package bundles Electron without diary data and exposes native platform behavior', async () => {
  const [manifestText, main, preload, iconScript, buildScript] = await Promise.all([
    readFile(join(ROOT, 'package.json'), 'utf8'),
    readFile(join(ROOT, 'electron', 'main.mjs'), 'utf8'),
    readFile(join(ROOT, 'electron', 'preload.cjs'), 'utf8'),
    readFile(join(ROOT, 'scripts', 'generate-icon.mjs'), 'utf8'),
    readFile(join(ROOT, 'scripts', 'build-platform.mjs'), 'utf8')
  ]);
  const manifest = JSON.parse(manifestText);

  assert.equal(manifest.scripts.start, 'node scripts/start-electron.mjs');
  assert.equal(manifest.scripts.dev, 'node scripts/start-electron.mjs');
  assert.match(manifest.scripts['build:win'], /electron-builder --win nsis portable/);
  assert.match(manifest.scripts['pack:win'], /electron-builder --win --dir/);
  assert.match(manifest.devDependencies?.electron, /^\^43\./);
  assert.match(manifest.devDependencies?.['electron-builder'], /^\^26\./);
  assert.equal(manifest.build.appId, 'dev.local.shiguang.diary');
  assert.equal(manifest.build.win.icon, 'build/icon.ico');
  assert.match(manifest.build.nsis.artifactName, /-setup\.\$\{ext\}$/);
  assert.match(manifest.build.portable.artifactName, /-portable\.\$\{ext\}$/);
  assert.deepEqual(manifest.build.files, ['electron/**/*', 'public/**/*', 'package.json']);
  assert.doesNotMatch(manifest.build.files.join('\n'), /Diary|\.shiguang/);
  assert.match(main, /process\.platform === 'win32'[\s\S]*?setAppUserModelId/);
  assert.match(main, /process\.platform === 'darwin' \? 'hiddenInset' : isWindows \? 'hidden' : 'default'/);
  assert.match(main, /titleBarOverlay: windowControlsOverlayOptions\(\)/);
  assert.match(main, /backgroundMaterial: windowsBackgroundMaterial\(\)/);
  assert.match(main, /WINDOWS_BACKGROUND_MATERIAL = 'acrylic'/);
  assert.match(main, /window\.setBackgroundMaterial\(windowsBackgroundMaterial\(\)\)/);
  assert.doesNotMatch(main, /SetWindowCompositionAttribute|ffi-napi|powershell\.exe/i);
  assert.match(main, /passwordStoreRequiresRestart: process\.platform === 'linux'/);
  assert.match(preload, /platform: process\.platform/);
  assert.match(iconScript, /build', 'icon\.ico'/);
  assert.match(buildScript, /win32: 'build:win'/);
  assert.match(buildScript, /linux: 'build:arch'/);
});
