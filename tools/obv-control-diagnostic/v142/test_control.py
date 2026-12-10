import unittest, math
import numpy as np
from v142.conservative_screen import check,exact_interval
class Guard(unittest.TestCase):
 def test_small(self): self.assertIsNone(exact_interval([1]*4));self.assertIsNotNone(exact_interval([1]*6));self.assertAlmostEqual(exact_interval([1]*6)[1],.96875)
 def test_null(self): self.assertEqual(check([[[100,100,100]]*6]*8,'INCONCLUSIVE','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'INCONCLUSIVE')
 def test_clear(self): self.assertEqual(check([[[100,60,100]]*6]*8,'POSITIVE_BLOCK_SCREEN','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'POSITIVE_BLOCK_SCREEN')
 def test_negative(self): self.assertEqual(check([[[100,180,100]]*6]*8,'NEGATIVE_BLOCK_SCREEN','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'NEGATIVE_BLOCK_SCREEN')
 def test_cancelled_noise(self):
  a=[[[100,80,150],[100,80,100/1.5]]*3]*8
  self.assertEqual(check(a,'POSITIVE_BLOCK_SCREEN','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'INCONCLUSIVE_ADDITIONAL_GUARD')
 def test_same_process(self): self.assertIn('NO_INDEPENDENT_BLOCK_EVIDENCE',check([[[100,50,100]]*6]*8,'POSITIVE_SCREEN','SAME_PROCESS')['reasons'])
 def test_no_upgrade(self): self.assertEqual(check([[[100,50,100]]*6]*8,'INCONCLUSIVE','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'INCONCLUSIVE')
 def test_invalid(self):
  for x in ([],[[[0,1,1]]],[[[float('nan'),1,1]]]):
   with self.assertRaises(ValueError):check(x,'INCONCLUSIVE','UNKNOWN')
 def test_a2(self): self.assertEqual(check([[[100,96,95]]*6]*8,'POSITIVE_BLOCK_SCREEN','DISTINCT_PROCESS_INPUT_CONDITIONAL')['screen'],'INCONCLUSIVE_ADDITIONAL_GUARD')
if __name__=='__main__':unittest.main(verbosity=2)
