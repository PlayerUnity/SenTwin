using MockAccountDemo;
using SenTwin.ScriptCore;
using SenTwin.ScriptHost;
namespace SenTwin.ScriptTests;
internal static class MockAccountTests
{
    private static void Check(bool ok,string message) { if(!ok)throw new InvalidOperationException(message); }
    internal static unsafe void Run() {
        var flow=new MockAccountFlow();flow.Open(DemoPage.Login);
        Check(!flow.Submit("","","")&&flow.Phase==DemoPhase.Error,"Required validation");
        flow.Open(DemoPage.Register);Check(!flow.Submit("demo","a","b"),"Confirm password validation");
        Check(flow.Submit("demo","test-only","test-only"),"Simulated request starts");
        ulong old=flow.Generation;Check(!flow.Submit("demo","another","another")&&flow.RequestCount==1,"Duplicate submit rejected");
        flow.Open(DemoPage.Login);Check(!flow.Complete(old),"Page switch rejects stale completion");
        Check(flow.Submit("fail","test-only",""),"Failure scenario starts");for(int i=0;i<6;i++)flow.Advance(.25f);
        Check(flow.Phase==DemoPhase.Error,"Deterministic failure");
        Check(flow.Submit("cancel","test-only",""),"Cancel scenario starts");for(int i=0;i<6;i++)flow.Advance(.25f);
        Check(flow.Phase==DemoPhase.Idle,"Deterministic cancel");
        Check(flow.Submit("demo","test-only",""),"Success scenario starts");old=flow.Generation;flow.Close();
        Check(!flow.Complete(old)&&!flow.Submit("demo","test-only",""),"Stop/close rejects results");
        flow.Open(DemoPage.Login);flow.Submit("demo","test-only","");for(int i=0;i<6;i++)flow.Advance(.25f);
        Check(flow.Page==DemoPage.Welcome&&flow.Phase==DemoPhase.Success&&!flow.Message.Contains("test-only"),"Success has no credential echo");

        var bridge=new Bridge();using var installed=ScriptRuntimeApi.InstallBridge(bridge);
        var probe=new Probe();var handle=new GameObjectHandle("owner",41,1);
        var input=new RuntimeInputSnapshot(1,41,1,1,1,null,0,true,Vector2.Zero);
        void Invoke(ScriptLifecycleCallback callback)=>ScriptTypeCatalog.InvokeUserApi(probe,callback,handle,default,input,uiClickTarget:"field");
        Invoke(ScriptLifecycleCallback.Enable);Invoke(ScriptLifecycleCallback.UIInputFieldChanged);
        Check(probe.Changes==1&&bridge.SilentWrites==1,"Idempotent subscription and callback mutation");
        Invoke(ScriptLifecycleCallback.UIInputFieldSubmit);Invoke(ScriptLifecycleCallback.UIInputFieldEndEdit);
        Check(probe.Submits==1&&probe.Ends==1,"Submit and end-edit are distinct");
        bridge.Instance++;Invoke(ScriptLifecycleCallback.UIInputFieldChanged);
        Check(probe.Changes==1,"Recreated component cannot receive old subscription");
        Invoke(ScriptLifecycleCallback.Disable);Invoke(ScriptLifecycleCallback.UIInputFieldSubmit);
        Check(probe.Submits==1,"Disable clears subscriptions");
        bridge.Valid=false;
        bool rejected=false;try{Invoke(ScriptLifecycleCallback.Enable);}catch(InvalidGameObjectHandleException){rejected=true;}
        Check(rejected,"Expired Script generation rejected");
    }
    private sealed class Probe:SenTwinBehaviour {
        internal int Changes,Submits,Ends;
        public override void OnEnable() {
            var field=RuntimeUI.InputField("field");Action changed=()=>{Changes++;field.SetTextWithoutNotify("replacement");};
            field.SubscribeValueChanged(changed);field.SubscribeValueChanged(changed);
            field.SubscribeSubmit(()=>Submits++);field.SubscribeEndEdit(()=>Ends++);
        }
    }
    private sealed class Bridge:IScriptRuntimeBridge {
        internal ulong Instance=1;internal bool Valid=true;internal int SilentWrites;
        public bool IsHandleValid(in GameObjectHandle handle)=>Valid&&handle.PlaySession==41;
        public RuntimeApiResult ReadInputField(in GameObjectHandle caller,string target,ulong expected,out ulong identity,out string text) {
            identity=Instance;text="";return IsHandleValid(caller)&&(expected==0||expected==Instance)?RuntimeApiResult.Ok:RuntimeApiResult.Fail("Expired field.");
        }
        public RuntimeApiResult SubmitInputField(in GameObjectHandle caller,string target,ulong identity,string property,object value) {
            if(identity!=Instance)return RuntimeApiResult.Fail("Expired field.");if(property=="silent")SilentWrites++;return RuntimeApiResult.Ok;
        }
        public RuntimeApiResult ReadLocalTransform(in GameObjectHandle h,out TransformSnapshot t){t=TransformSnapshot.Identity;return RuntimeApiResult.Ok;}
        public RuntimeApiResult SubmitTransformMutation(in GameObjectHandle h,in TransformMutation m)=>RuntimeApiResult.Ok;
        public RuntimeApiResult EnqueueConsoleMessage(in GameObjectHandle h,ScriptLogLevel l,string message)=>throw new InvalidOperationException("Demo must not log input.");
    }
}
