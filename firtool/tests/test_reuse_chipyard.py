#!/usr/bin/env python3
"""Exercise bootstrap safety without running compilers or touching real checkouts."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from version_fixture import configure_product, commit, git

SCRIPT = Path(__file__).resolve().parents[1] / '.build_chipyard.sh'


class ReuseChipyardTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        physical = self.base / 'physical'
        physical.mkdir()
        linked = self.base / 'linked'
        linked.symlink_to(physical.resolve(), target_is_directory=True)
        # Exercise the same path aliasing as hosts with /tmp -> /home/tmp.
        self.base = linked
        self.product = self.base / 'cpphdl/firtool'
        self.product.mkdir(parents=True)
        shutil.copy2(SCRIPT, self.product / SCRIPT.name)
        self.source = self.base / 'existing chipyard'
        (self.source / 'sims/verilator').mkdir(parents=True)
        (self.source / 'build.sbt').write_text('local changes\n')
        (self.source / 'env.sh').touch()
        subprocess.run(['git', '-C', str(self.source), 'init', '-q'], check=True)
        configure_product(self.product, self.source)
        prefix = self.source / '.conda-env/riscv-tools'
        for name in ('lib/libfesvr.a', 'lib/libriscv.a', 'riscv64-unknown-elf/lib/htif_nano.specs',
                     'bin/riscv64-unknown-elf-gcc'):
            path = prefix / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        (prefix / 'bin/riscv64-unknown-elf-gcc').chmod(0o755)
        verilator = prefix.parent / 'bin/verilator'
        verilator.parent.mkdir()
        verilator.touch()
        verilator.chmod(0o755)
        self.marker = self.source / '.conda-env/keep-me'
        self.marker.write_text('prepared environment\n')
        self.log = self.base / 'calls'
        for name in ('.build_rocket64_cpphdl.sh', '.run_rocket64_cpphdl.sh'):
            path = self.product / name
            path.write_text('#!/bin/sh\nprintf "%s\\n" "$0" >> "$TEST_LOG"\n')
            path.chmod(0o755)
        self.env = {**os.environ, 'CHIPYARD_SOURCE_DIR': str(self.source),
                    'CPPHDL_TOOL': '/bin/true', 'TEST_LOG': str(self.log),
                    'CHIPYARD_RUN_SMOKE_TESTS': '1'}

    def run_bootstrap(self):
        return subprocess.run(['bash', str(self.product / SCRIPT.name)],
                              env=self.env, text=True, capture_output=True)

    def use_local_upstream(self):
        del self.env['CHIPYARD_SOURCE_DIR']
        fixture_home = self.base / 'home'
        fixture_home.mkdir()
        self.env.update(HOME=str(fixture_home), GIT_ALLOW_PROTOCOL='file', GIT_CONFIG_COUNT='1',
                        GIT_CONFIG_KEY_0=f'url.{self.source.as_uri()}.insteadOf',
                        GIT_CONFIG_VALUE_0='https://github.com/ucb-bar/chipyard.git')
        (self.source / 'sims/verilator/Makefile').touch()

    def test_fresh_checkout_uses_pin_and_nested_overrides(self):
        self.use_local_upstream()
        library = self.base / 'library'
        rocket = self.base / 'rocket'
        for repo in (library, rocket):
            repo.mkdir()
            git(repo, 'init', '-q')
        (library / 'base').touch()
        commit(library)
        git(rocket, '-c', 'protocol.file.allow=always', 'submodule', 'add',
            str(library), 'dependencies/library')
        commit(rocket)
        git(self.source, '-c', 'protocol.file.allow=always', 'submodule', 'add',
            str(rocket), 'generators/rocket')
        commit(self.source)
        lock = configure_product(self.product, self.source)

        (self.source / 'moving-head').touch()
        commit(self.source)
        (rocket / 'rocket-override').touch()
        (library / 'library-override').touch()
        lock['chipyard'].update(required_submodules=['generators/rocket'], overrides={
            'generators/rocket': commit(rocket),
            'generators/rocket/dependencies/library': commit(library),
        })
        (self.product / 'revisions.json').write_text(json.dumps(lock))

        result = self.run_bootstrap()
        self.assertEqual(result.returncode, 0, result.stderr)
        checkout = self.product / 'chipyard'
        self.assertFalse(checkout.is_symlink())
        self.assertEqual(git(checkout, 'rev-parse', 'HEAD'), lock['chipyard']['commit'])
        self.assertEqual(git(checkout, 'rev-parse', '--abbrev-ref', 'HEAD'), 'HEAD')
        for path, revision in lock['chipyard']['overrides'].items():
            self.assertEqual(git(checkout / path, 'rev-parse', 'HEAD'), revision)

    def test_failed_fetch_can_be_retried(self):
        self.use_local_upstream()
        commit(self.source)
        lock = configure_product(self.product, self.source)
        lock_file = self.product / 'revisions.json'
        valid_lock = lock_file.read_text()
        lock['chipyard']['commit'] = '0' * 40
        lock_file.write_text(json.dumps(lock))

        result = self.run_bootstrap()
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.product / 'chipyard').exists())
        self.assertEqual(list((self.product / '.cache').iterdir()), [])

        lock_file.write_text(valid_lock)
        result = self.run_bootstrap()
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_reuse_and_repeat_preserve_checkout(self):
        for _ in range(2):
            result = self.run_bootstrap()
            self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue((self.product / 'chipyard').is_symlink())
        self.assertEqual((self.product / 'chipyard').resolve(), self.source.resolve())
        self.assertEqual(self.marker.read_text(), 'prepared environment\n')
        self.assertEqual((self.source / 'build.sbt').read_text(), 'local changes\n')
        self.assertEqual(len(self.log.read_text().splitlines()), 4)

    def test_sourcing_keeps_verilator_helpers_without_building(self):
        result = subprocess.run(
            ['bash', '-c', 'source "$1"; declare -F build_simulator', '_',
             str(self.product / SCRIPT.name)], env=self.env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('build_simulator', result.stdout)
        self.assertFalse(self.log.exists())

    def test_conda_activation_uses_hook_without_base_profile(self):
        bin_dir = self.base / 'bin'
        bin_dir.mkdir()
        conda = bin_dir / 'conda'
        conda.write_text('''#!/bin/bash
case "$*" in
    'info --base') echo /usr ;;
    'shell.bash hook')
        [[ "$CONDA_AUTO_ACTIVATE_BASE" == false ]] || exit 1
        cat <<'HOOK'
conda() {
    if [[ $1 == activate ]]; then
        printf '%s\\n' "$2" >> "$TEST_LOG"
        export CONDA_PREFIX="$2"
    else
        command conda "$@"
    fi
}
HOOK
        ;;
    *) exit 1 ;;
esac
''')
        conda.chmod(0o755)
        (self.source / 'conda-reqs').mkdir()
        (self.source / 'conda-reqs/chipyard-base.yaml').write_text(
            '- sysroot_linux-64=2.34\n')
        (self.source / 'scripts').mkdir()
        activate = 'source $(conda info --base)/etc/profile.d/conda.sh'
        setup = self.source / 'scripts/build-setup.sh'
        setup.write_text(f'''
set -e
{activate} &&
conda activate "$PWD/.conda-lock-env"
cat > env.sh <<'ENV'
{activate}
conda activate "$PWD/.conda-env"
ENV
''')
        result = subprocess.run(
            ['bash', '-c', '''
source "$1"
patch_conda_setup
bash scripts/build-setup.sh
source_chipyard_env
[[ "$CONDA_PREFIX" == "$ROOT/.conda-env" ]]
''', '_', str(self.product / SCRIPT.name)],
            env={**self.env, 'PATH': str(bin_dir) + os.pathsep + self.env['PATH']},
            text=True, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.log.read_text().splitlines(), [
            str(self.source.resolve() / '.conda-lock-env'),
            str(self.source.resolve() / '.conda-env'),
        ])
        env_file = self.source / 'env.sh'
        self.assertNotIn('conda info --base', env_file.read_text())
        env_file.write_text(f'{activate}\nconda activate "$PWD/.conda-env"\n')
        result = subprocess.run(
            ['bash', '-c', 'source "$1"; source_chipyard_env', '_',
             str(self.product / SCRIPT.name)],
            env={**self.env, 'PATH': str(bin_dir) + os.pathsep + self.env['PATH']},
            text=True, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn('conda info --base', env_file.read_text())

    def test_missing_environment_and_fesvr_are_prepared_once(self):
        (self.source / '.conda-env/bin/verilator').unlink()
        (self.source / '.conda-env/riscv-tools/lib/libfesvr.a').unlink()
        command = '''
source "$1"
apply_local_fixes() { :; }
make_conda_env() {
  echo conda >> "$TEST_LOG"
  touch .conda-env/bin/verilator
  chmod +x .conda-env/bin/verilator
}
source_chipyard_env() { :; }
configure_host_compilers() { :; }
install_fesvr_and_libgloss() {
  echo fesvr >> "$TEST_LOG"
  touch "$RISCV/lib/libfesvr.a"
}
prepare_chipyard_environment
prepare_chipyard_environment
'''
        result = subprocess.run(['bash', '-c', command, '_', str(self.product / SCRIPT.name)],
                                env=self.env, capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.log.read_text().splitlines(), ['conda', 'fesvr'])
        self.assertEqual(self.marker.read_text(), 'prepared environment\n')

    def test_build_without_simulation(self):
        self.env['CHIPYARD_RUN_SMOKE_TESTS'] = '0'
        self.assertEqual(self.run_bootstrap().returncode, 0)
        self.assertEqual(len(self.log.read_text().splitlines()), 1)

    def test_missing_source_does_not_clone(self):
        self.env['CHIPYARD_SOURCE_DIR'] = str(self.base / 'missing')
        self.assertNotEqual(self.run_bootstrap().returncode, 0)
        self.assertFalse((self.product / 'chipyard').exists())
        self.assertFalse(self.log.exists())

    def test_broken_link_is_not_replaced(self):
        link = self.product / 'chipyard'
        link.symlink_to(self.base / 'missing')
        self.assertNotEqual(self.run_bootstrap().returncode, 0)
        self.assertEqual(link.readlink(), self.base / 'missing')
        self.assertFalse(self.log.exists())

    def test_different_existing_checkout_is_not_retargeted(self):
        other = self.base / 'other'
        (other / 'sims/verilator').mkdir(parents=True)
        (other / 'build.sbt').touch()
        link = self.product / 'chipyard'
        link.symlink_to(other)
        self.assertNotEqual(self.run_bootstrap().returncode, 0)
        self.assertEqual(link.resolve(), other.resolve())
        self.assertFalse(self.log.exists())

    def test_wrong_revision_is_rejected_without_checkout_or_build(self):
        (self.source / 'new-file').write_text('new revision\n')
        revision = commit(self.source)
        self.env['ALLOW_UNPINNED_CHIPYARD'] = '1'
        result = self.run_bootstrap()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('required', result.stderr)
        self.assertEqual(subprocess.check_output(['git', '-C', str(self.source), 'rev-parse', 'HEAD'],
                                                text=True).strip(), revision)
        self.assertFalse(self.log.exists())

    def test_fixture_commit_does_not_require_a_signing_key(self):
        for key, value in (('commit.gpgsign', 'true'), ('gpg.program', '/bin/false')):
            subprocess.run(['git', '-C', str(self.source), 'config', key, value], check=True)
        (self.source / 'fixture-change').write_text('unsigned test fixture\n')
        revision = commit(self.source)
        self.assertEqual(len(revision), 40)
        result = self.run_bootstrap()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('required', result.stderr)
        self.assertFalse(self.log.exists())


if __name__ == '__main__':
    unittest.main()
