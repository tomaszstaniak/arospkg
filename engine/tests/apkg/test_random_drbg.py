"""The generator the ABIv11 builds take the engine's random bytes from."""
import subprocess, tempfile, unittest
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
PARTS = ENGINE / 'components/arospkg'
# With the configuration the AROS programs are built with.
PARTS_OF_MBEDTLS = ('ctr_drbg', 'aes', 'platform_util', 'constant_time')


class RandomDrbg(unittest.TestCase):
    def test_seed_reseed_and_a_source_that_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            program = Path(tmp) / 'random_drbg_test'
            library = PARTS / 'third_party/mbedtls'
            subprocess.run(
                ['cc', '-O1', '-std=gnu11', '-Wall', '-fsanitize=address,undefined',
                 '-DMBEDTLS_CONFIG_FILE=<mbedtls_config.h>', '-DMBEDTLS_TEST_SW_INET_PTON',
                 '-I', ENGINE / 'tests/apkg/random', '-I', PARTS / 'src/tls', '-I', library / 'include',
                 '-I', library / 'library', ENGINE / 'tests/apkg/random/random_drbg_test.c',
                 PARTS / 'src/tls/random_drbg.c',
                 *(library / 'library' / f'{n}.c' for n in PARTS_OF_MBEDTLS), '-o', program], check=True)
            result = subprocess.run([program], capture_output=True, text=True)
            self.assertEqual((result.returncode, result.stdout), (0, 'ok\n'), result.stderr)


if __name__ == '__main__':
    unittest.main()
