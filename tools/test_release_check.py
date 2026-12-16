"""Offline checks. Never build, sign, or connect to production services."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import release_check as gate


class ReleaseTest(unittest.TestCase):
    def setUp(self):
        gate.out.clear()
        self.addCleanup(gate.out.clear)

    def test_panel_missing_or_commented_data(self):
        import re
        target = gate.read('firmware/p4/components/plat_display/panel_dxq325101.c')
        self.assertEqual(gate.panel_gaps(target), ['行场时序', '像素格式'])
        fake = target.replace('PANEL_FMT_UNKNOWN', 'PANEL_FMT_RGB888')
        names = ('hsa', 'hbp', 'hfp', 'vsa', 'vbp', 'vfp')
        for name in names:
            fake = fake.replace('.'+name+' = 0,', '.'+name+' = 4,')
        self.assertEqual(gate.panel_gaps(fake), [])
        for name in names:
            missing = fake.replace('.'+name+' = 4,', '/* .'+name+' = 4, */')
            self.assertIn('行场时序', gate.panel_gaps(missing))
        for field in ('lanes','lane_mbps','nonburst_sync_pulses','bright_bytes','bright_max','init'):
            self.assertTrue(gate.panel_gaps(re.sub(r'\.'+field+r'\s*=', '.missing =', fake)))

    def test_cloud(self):
        self.assertTrue(gate.valid_cloud('https://example.org:443/pn'))
        for value in [1, 'http://cloud', 'https://', 'https://user@host',
                      'https://bad:abc', 'https://host:0', 'https://[bad',
                      'https://host/a?b', 'https://host#x', 'https://host /path']:
            self.assertFalse(gate.valid_cloud(value), value)

    def test_missing_cloud(self):
        with patch.object(gate, 'read', return_value='{}'):
            gate.check_app()
        self.assertTrue(any(item[1] == gate.BLOCK and '没有云端地址' in item[2] for item in gate.out))

    def ledger(self, results):
        gate.out.clear()
        row = '| TEST-01 例 | 前提 | 操作 | 背夹 | 手机 | 云端 | V2 V5 V6 | 事件 | ' + results + ' |'
        with patch.object(gate, 'read', return_value='一共 1 条用例\n' + row):
            gate.check_docs()
        return [x[2] for x in gate.out]

    def test_partial(self):
        self.assertEqual(len(self.ledger('V2 过')), 2)
        self.assertEqual(len(self.ledger('V2 过；V5 过；V6 跑不了：缺样机')), 1)
        self.assertEqual(self.ledger('V2 过；V5 过；V6 过'), [])
        self.assertTrue(self.ledger('V2 没过：失败；V5 过；V6 过'))

    def test_missing(self):
        with patch.object(gate, 'read', return_value=''):
            gate.check_docs()
        self.assertEqual(gate.out[0][1], gate.BLOCK)

    def test_wrong_build_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            script = Path(__file__).with_name('fw_build.sh')
            local = Path(tmp) / script.name
            shutil.copyfile(script, local)
            run = subprocess.run(['zsh', str(local), 'p4'], text=True,
                                 env={'HOME': tmp, 'PATH': os.environ['PATH'], 'PN_RELEASE':'1',
                                      'PN_BUILD_TAG':'qa', 'PN_C6_BUILD':tmp+'/fw-c6'},
                                 capture_output=True)
            self.assertEqual(run.returncode, 2, run.stderr)
            self.assertIn('fw-c6-release-qa', run.stdout)


if __name__ == '__main__':
    unittest.main()
