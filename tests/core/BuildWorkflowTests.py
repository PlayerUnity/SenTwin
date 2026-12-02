"""Build-policy regression checks; never compile the full regression suite here."""
import json
import sys
import re
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(sys.argv.pop(1)) if len(sys.argv) > 1 else ROOT / 'build'


class BuildWorkflowTests(unittest.TestCase):
    def test_daily_only_presets_keep_advanced_targets_out_of_menu(self):
        presets = json.loads((ROOT / 'CMakePresets.json').read_text(encoding='utf-8'))
        builds = {p['name']: p for p in presets['buildPresets'] if p['name'].startswith('windows-')}
        self.assertEqual(set(builds), {'windows-debug', 'windows-release'})
        visible_configures = {p['name'] for p in presets['configurePresets']
                              if not p.get('hidden', False) and p['name'].startswith('windows-')}
        self.assertEqual(visible_configures, {'windows-debug', 'windows-release'})
        for mode in ('debug', 'release'):
            name = 'windows-' + mode
            self.assertEqual(builds[name]['targets'], ['SenTwinEditor'])
            self.assertEqual(builds[name]['jobs'], 6)
            self.assertEqual(builds[name]['configuration'], mode.capitalize())
        base = next(p for p in presets['configurePresets'] if p['name'] == 'windows-base')
        self.assertEqual(base['binaryDir'], '${sourceDir}/build/sentwin')
        self.assertEqual(base['cacheVariables']['CMAKE_INSTALL_PREFIX'],
                         '${sourceDir}/build/sentwin/install/${presetName}')
        self.assertNotIn('BUILD_TESTING', base['cacheVariables'])

    def references(self, target):
        project = BUILD / (target + '.vcxproj')
        if not project.exists():
            self.skipTest('Visual Studio generated projects not available')
        tree = ET.parse(project)
        return {Path(e.attrib['Include'].replace('\\', '/')).stem
                for e in tree.iter() if e.tag.endswith('ProjectReference') and 'Include' in e.attrib}

    def test_release_startup_paths_are_entry_point_local(self):
        project = BUILD / 'SenTwinEditor.vcxproj'
        if not project.exists():
            self.skipTest('Visual Studio generated projects not available')
        tree = ET.parse(project)
        entries = [e for e in tree.iter() if e.tag.endswith('ClCompile')
                   and e.attrib.get('Include', '').replace('\\', '/').endswith('/src/main.cpp')]
        self.assertEqual(len(entries), 1)
        release_definitions = '\n'.join(e.text or '' for e in entries[0]
                                        if e.tag.endswith('PreprocessorDefinitions')
                                        and 'Release|x64' in e.attrib.get('Condition', ''))
        for name in ('ROOT', 'SHADER_DIR', 'DOTNET_ROOT', 'MANAGED_ASSEMBLIES_DIR', 'SCRIPT_COMPILER'):
            self.assertIn('SENTWIN_DEVELOPMENT_' + name + '=', release_definitions)
        self.assertNotIn('SENTWIN_DEVELOPMENT_PROJECT_FALLBACK', release_definitions)
        for group in tree.iter():
            if group.tag.endswith('ItemDefinitionGroup') and "=='Release|x64'" in group.attrib.get('Condition', ''):
                self.assertNotIn('SENTWIN_DEVELOPMENT_ROOT', ''.join(group.itertext()))

    def test_default_graph_excludes_tests(self):
        cache = (BUILD / 'CMakeCache.txt').read_text(encoding='utf-8')
        if 'SENTWIN_BUILD_TESTS_BY_DEFAULT:BOOL=ON' in cache:
            self.skipTest('Explicit opt-in to test builds')
        references = self.references('ALL_BUILD')
        self.assertIn('SenTwinEditor', references)
        self.assertFalse([t for t in references if t.startswith('SenTwin') and t.endswith('Tests')])
        self.assertGreater(len(self.references('SenTwinAllTestsBuild')), 100)

    def test_install_dependencies(self):
        references = self.references('SenTwinEditorInstall')
        self.assertTrue({'SenTwinEditor', 'SenTwinManagedDistribution'}.issubset(references))
        if (BUILD / 'SenTwinPlayer.vcxproj').exists():
            self.assertIn('SenTwinPlayer', references)
        self.assertFalse([t for t in references if t.endswith('Tests')])
        project = BUILD / 'SenTwinEditorInstall.vcxproj'
        if project.exists():
            self.assertIn('-DSENTWIN_DEVELOPMENT_INSTALL=ON', project.read_text(encoding='utf-8'))

    def package_fixture(self, component, root):
        script = BUILD / ('Verify' + component + 'Package.cmake')
        if not script.exists():
            self.skipTest('Configured verification scripts not available')
        text = script.read_text(encoding='utf-8')
        editor = re.search(r'set\(_editor "([^"]+)"\)', text)
        required = re.search(r'set\(_required\s+(.*?)\)\s*', text, re.S).group(1)
        files = re.findall(r'"([^"]+)"', required)
        files += re.findall(r'list\(APPEND _required "([^"]+)"\)', text)
        for name in files:
            if editor:
                name = name.replace('${_editor}', editor.group(1))
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        dll_root = root / (editor.group(1) if editor else 'Hub')
        (dll_root / 'fixture.dll').touch()
        return script, dll_root

    def verify_package(self, component, root, development=False):
        cache = (BUILD / 'CMakeCache.txt').read_text(encoding='utf-8')
        cmake = re.search(r'^CMAKE_COMMAND:INTERNAL=(.+)$', cache, re.M).group(1)
        return subprocess.run([cmake, '-DCMAKE_INSTALL_PREFIX=' + str(root),
                               '-DCMAKE_INSTALL_COMPONENT=' + component,
                               '-DSENTWIN_DEVELOPMENT_INSTALL=' + ('ON' if development else 'OFF'),
                               '-P', str(BUILD / ('Verify' + component + 'Package.cmake'))],
                              capture_output=True, text=True)

    def test_editor_development_coexistence_keeps_package_checks(self):
        with tempfile.TemporaryDirectory(prefix='editor-install-policy-') as directory:
            root = Path(directory)
            _, editor = self.package_fixture('Editor', root)
            (root / 'Hub').mkdir()
            strict = self.verify_package('Editor', root)
            self.assertNotEqual(strict.returncode, 0)
            self.assertIn('forbidden entry: Hub', strict.stderr)
            self.assertEqual(self.verify_package('Editor', root, True).returncode, 0)
            (root / 'Library').mkdir()
            self.assertIn('forbidden entry: Library', self.verify_package('Editor', root, True).stderr)
            (root / 'Library').rmdir()
            (editor / 'Runtime/dotnet/sdk').mkdir()
            self.assertIn('SDK-only content', self.verify_package('Editor', root, True).stderr)
            (editor / 'Runtime/dotnet/sdk').rmdir()
            (editor / 'SenTwinEditor.exe').unlink()
            self.assertIn('package is incomplete', self.verify_package('Editor', root, True).stderr)

    def test_hub_development_coexistence_keeps_runtime_isolation(self):
        with tempfile.TemporaryDirectory(prefix='hub-install-policy-') as directory:
            root = Path(directory)
            _, hub = self.package_fixture('Hub', root)
            (root / 'Editors').mkdir()
            self.assertIn('forbidden entry: Editors', self.verify_package('Hub', root).stderr)
            self.assertEqual(self.verify_package('Hub', root, True).returncode, 0)
            (hub / 'nethost.dll').touch()
            self.assertIn('must not carry the project script runtime',
                          self.verify_package('Hub', root, True).stderr)


if __name__ == '__main__':
    unittest.main()
