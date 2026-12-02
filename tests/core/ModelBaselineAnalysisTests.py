"""Synthetic unit fixtures validate the analyzer only, never performance evidence."""
import importlib.util
import json
import tempfile
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location('baseline', Path(__file__).parents[2]/'tools/analyze_model_baseline.py')
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)

class AnalysisTests(unittest.TestCase):
    def test_percentile(self):
        self.assertEqual(baseline.percentile(range(1,101)), dict(samples=100,p50=50,p95=95,max=100))
        self.assertIsNone(baseline.percentile([]))

    def test_grouping_and_gpu_join(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary)
            fields=['HostFrame','DemandLod','DemandSources','DemandCandidates','DemandPriority','DemandHistorySort',
                'DemandResidency','DemandBudget','DemandRestore','PriorityFrustum','PriorityProjection','PriorityHistory',
                'ResidencyState','ResidencyRange','ResidencyPoolLock','ResidencyAllocatorLock','ResidencyPageLookup',
                'ResidencyAllocationCheck','ResidencyHistory','BudgetSort','Visibility','VisibilityKey','VisibilityCandidates',
                'References','InFlightReferences']
            fields += ['CommandRecordExclusive','Shadow','BatchPreparation','StaticBatchBuild','InstanceUpdate',
                'MaterialBinding','DescriptorLookup','DescriptorCreate','DrawGuardPreparation','CullCommandRecord',
                'DrawTraversal','IndexedCommandRecord','LegacyCommandRecord','PipelineBufferBind',
                'SceneModelRecordExclusive','GameModelRecordExclusive']
            lines=['FRAME_SAMPLE_SCHEMA '+','.join(fields)]
            for i in range(1,9):
                if i in (3,5,7): lines.append('FRAME_WINDOW Context=1 Frames=2 Samples=2 Dropped=0')
                lines.append(f'FRAME_SAMPLE Id={i} Context=1 Flags={1 if i==1 else 0} Values='+','.join(['1000']+['1']*(len(fields)-1)))
                lines.append(f'GPU_FRAME_SAMPLE Id={i} Context=1 Flags=0 ExecuteMs={i}')
                if i in (4,6,8): lines.append('FRAME_RECORD_COUNTER Context=1 Name=ModelDrawCalls Count=6 PerFrame=3')
            lines.append('GPU_FRAME_SAMPLE Id=3 Context=1 Flags=0 ExecuteMs=10')
            lines += ['GPU_PASS_SAMPLE Id=3 Context=1 Flags=0 Name=SceneModel ExecuteMs=2',
                      'GPU_PASS_SAMPLE Id=3 Context=1 Flags=0 Name=SceneModel ExecuteMs=3']
            (root/'trace.log').write_text('\n'.join(lines),encoding='utf-8')
            (root/'resources.json').write_text(json.dumps(dict(samples=[])),encoding='utf-8')
            result=baseline.analyze(root,warmup=1,seconds=2)
            self.assertEqual(result['valid_windows'],3)
            self.assertEqual(result['loading_frames'],1)
            self.assertEqual(result['windows'][0]['first_id'],3)
            self.assertEqual(result['windows'][0]['actual_fps'],1)
            self.assertEqual(result['windows'][0]['gpu_execute_ms']['max'],13)
            self.assertEqual(result['windows'][0]['gpu_pass_ms']['SceneModel'],
                             dict(samples=1,p50=5,p95=5,max=5))
            self.assertNotIn('SceneHiZ', result['windows'][0]['gpu_pass_ms'])
            self.assertEqual(result['windows'][0]['stages_ms']['BudgetTotal']['max'],2)
            self.assertEqual(result['windows'][0]['stages_ms']['CommandRecordTotal']['max'],19)
            self.assertEqual(result['windows'][0]['stages_ms']['IndexedSubmitAndBind']['max'],2)
            self.assertEqual(result['windows'][0]['counters_per_frame']['ModelDrawCalls'],3)
            with (root/'trace.log').open('a') as output:
                output.write('\nGPU_PASS_SAMPLE Id=3 Context=1 Flags=0 Name=SelectionMask ExecuteMs=20')
            rejected=baseline.analyze(root,warmup=1,seconds=2)
            self.assertEqual(rejected['valid_windows'],2)
            self.assertEqual(len(rejected['rejected_windows']),1)
            with (root/'trace.log').open('a') as output:
                output.write('\nFRAME_WINDOW Context=1 Dropped=1')
            with self.assertRaises(ValueError): baseline.analyze(root)

if __name__=='__main__': unittest.main()
