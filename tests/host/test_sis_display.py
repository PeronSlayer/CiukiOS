"""SiS production owner gate (whole DDX, no donor implementation)."""
import test_sis_ddx
import unittest
class SisDisplayTests(unittest.TestCase):
    def test_production_glue(self):
        result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromName('test_glue',test_sis_ddx.SisDdx))
        self.assertTrue(result.wasSuccessful())
if __name__=='__main__':
    unittest.main()
