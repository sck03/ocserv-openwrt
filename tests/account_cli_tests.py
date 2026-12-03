"""Exercise the shipped interactive shell and Lua bridge on a private Linux PTY."""
import os
from pathlib import Path
import pty
import select
import signal
import sys
import tempfile
import termios
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
if sys.platform != 'linux':
    raise SystemExit('Run CLI PTY tests on Linux.')


class AccountCliTests(unittest.TestCase):
    def invoke(self, name='employee@home', mode='proxy', repeated='FixturePassword123', interrupt=False):
        with tempfile.TemporaryDirectory(prefix='lansyra-cli-') as directory:
            root = Path(directory)
            bridge = root / 'ocserv-account'
            bridge.write_text(f'''#!{sys.executable}
import sys
from pathlib import Path
sys.path.insert(0,{str(ROOT / 'tests')!r})
from lupa.lua51 import LuaRuntime
from lua_modules import install_modules
lua=LuaRuntime(unpack_returned_tuples=True);install_modules(lua)
lua.globals().arg=lua.table_from(sys.argv[1:])
lua.execute(''' + '''"""
package.loaded.nixio={getuid=function()return 0 end}
package.loaded["luci.model.ocserv_easy.backend"]={account_cli=function(name,password,mode)
    assert(name=="employee@home" and password=="FixturePassword123" and mode=="proxy")
    return {effect="updated_live"}
end}
""")
''' + f'''lua.execute(Path({str(ROOT / 'server/openwrt/luci-app-ocserv-easy/root/usr/libexec/ocserv-account')!r}).read_text().partition('\\n')[2])
''', encoding='utf-8')
            bridge.chmod(0o755)
            shell = root / 'add-user.sh'
            shell.write_text((ROOT / 'server/tools/add-user.sh').read_text(encoding='utf-8')
                             .replace('/usr/libexec/ocserv-account', str(bridge))
                             .replace('"$(id -u)"', '0'), encoding='utf-8')
            pid, terminal = pty.fork()
            if pid == 0:
                os.execv('/bin/sh', ['sh', str(shell), name, mode])
            output, sent, status = b'', 0, None
            try:
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if select.select([terminal], [], [], 0.1)[0]:
                        try:
                            chunk = os.read(terminal, 4096)
                        except OSError:
                            chunk = b''
                        output += chunk
                    if sent == 0 and b'Password: ' in output:
                        self.assertFalse(termios.tcgetattr(terminal)[3] & termios.ECHO)
                        if interrupt:
                            os.write(terminal, b'\x03')
                            sent = 2
                        else:
                            os.write(terminal, b'FixturePassword123\n');sent = 1
                    if sent == 1 and b'Repeat password: ' in output:
                        os.write(terminal, repeated.encode() + b'\n');sent = 2
                    ended, status = os.waitpid(pid, os.WNOHANG)
                    if ended:
                        break
                else:
                    os.kill(pid, signal.SIGKILL);os.waitpid(pid, 0)
                    self.fail('CLI did not finish')
                self.assertTrue(termios.tcgetattr(terminal)[3] & termios.ECHO)
                self.assertNotIn(b'FixturePassword123', output)
                return os.waitstatus_to_exitcode(status), output.decode()
            finally:
                os.close(terminal)

    def test_success_uses_shared_bridge_without_echoing_password(self):
        code, output = self.invoke()
        self.assertEqual(code, 0, output)
        self.assertIn('Account: updated_live', output)

    def test_mismatch_is_rejected(self):
        code, output = self.invoke(repeated='WrongPassword123')
        self.assertNotEqual(code, 0)
        self.assertIn('password_mismatch', output)

    def test_invalid_name_is_rejected_before_password_prompt(self):
        code, output = self.invoke(name='.invalid')
        self.assertNotEqual(code, 0)
        self.assertIn('invalid_username', output)
        self.assertNotIn('Password: ', output)

    def test_interrupt_restores_terminal_echo(self):
        code, _ = self.invoke(interrupt=True)
        self.assertNotEqual(code, 0)


if __name__ == '__main__':
    unittest.main()
