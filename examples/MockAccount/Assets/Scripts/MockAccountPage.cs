using System;
using System.Collections.Generic;
using SenTwin.ScriptCore;
namespace MockAccountDemo;

[ScriptTypeId("examples.mock-account.page.v1")]
public sealed class MockAccountPage : SenTwinBehaviour
{
    [SerializeField] public GameObjectId LoginUser = new("eb9804bc-0000-4000-8000-000000000010");
    [SerializeField] public GameObjectId LoginPassword = new("eb9804bc-0000-4000-8000-000000000011");
    [SerializeField] public GameObjectId RegisterUser = new("eb9804bc-0000-4000-8000-000000000020");
    [SerializeField] public GameObjectId RegisterPassword = new("eb9804bc-0000-4000-8000-000000000021");
    [SerializeField] public GameObjectId ConfirmPassword = new("eb9804bc-0000-4000-8000-000000000022");
    [SerializeField] public GameObjectId LoginPage = new("eb9804bc-0000-4000-8000-000000000002");
    [SerializeField] public GameObjectId RegisterPage = new("eb9804bc-0000-4000-8000-000000000003");
    [SerializeField] public GameObjectId WelcomePage = new("eb9804bc-0000-4000-8000-000000000004");
    [SerializeField] public GameObjectId StatusLabel = new("eb9804bc-0000-4000-8000-000000000005");
    private readonly List<IDisposable> _subscriptions = [];
    private readonly MockAccountFlow _flow = new();
    private UIInputFieldRef _user, _password, _registerUser, _registerPassword, _confirm;
    private bool _live, _lastBusy;
    private DemoPage _lastPage;
    private string _lastMessage = "";
    private static string Id(int suffix) => "eb9804bc-0000-4000-8000-" + suffix.ToString("x12");
    public override void OnEnable() {
        _live = true;
        _user=RuntimeUI.InputField(LoginUser.Value); _password=RuntimeUI.InputField(LoginPassword.Value);
        _registerUser=RuntimeUI.InputField(RegisterUser.Value); _registerPassword=RuntimeUI.InputField(RegisterPassword.Value);
        _confirm=RuntimeUI.InputField(ConfirmPassword.Value);
        foreach(var field in new[]{_user,_password,_registerUser,_registerPassword,_confirm}) {
            _subscriptions.Add(field.SubscribeSubmit(TrySubmit));
            _subscriptions.Add(field.SubscribeValueChanged(()=>{if(_live){_flow.Edited();Render(false);}}));
        }
        foreach(int button in new[]{0x12,0x23}) _subscriptions.Add(RuntimeUI.Button(Id(button)).SubscribeClick(TrySubmit));
        _subscriptions.Add(RuntimeUI.Button(Id(0x13)).SubscribeClick(()=>Switch(DemoPage.Register)));
        _subscriptions.Add(RuntimeUI.Button(Id(0x24)).SubscribeClick(()=>Switch(DemoPage.Login)));
        _subscriptions.Add(RuntimeUI.Button(Id(0x06)).SubscribeClick(()=>{_flow.Cancel();Render(true);}));
        _subscriptions.Add(RuntimeUI.Button(Id(0x30)).SubscribeClick(()=>Switch(DemoPage.Login)));
        _flow.Open(DemoPage.Login); Render(true);
    }
    private void Switch(DemoPage page) {
        if(!_live)return;
        _flow.Open(page); // Invalidates every previous simulated request.
        foreach(var field in new[]{_password,_registerPassword,_confirm})field.SetTextWithoutNotify("");
        Render(true);
    }
    private void TrySubmit() {
        if(!_live || _flow.Phase==DemoPhase.Submitting)return;
        bool registration=_flow.Page==DemoPage.Register;
        // Explicit, short-lived reads only. Never log, serialize or broadcast these values.
        _flow.Submit(registration?_registerUser.Text:_user.Text,
            registration?_registerPassword.Text:_password.Text,registration?_confirm.Text:"");
        Render(true);
    }
    public override void Update() {
        if(!_live)return;
        _flow.Advance(Time.DeltaTime); Render(false); // One Runtime scheduler; Pause freezes this delay.
    }
    private void Render(bool force) {
        bool busy=_flow.Phase==DemoPhase.Submitting;
        if(force || _lastPage!=_flow.Page) {
            RuntimeUI.Element(LoginPage.Value).SetActive(_flow.Page==DemoPage.Login);
            RuntimeUI.Element(RegisterPage.Value).SetActive(_flow.Page==DemoPage.Register);
            RuntimeUI.Element(WelcomePage.Value).SetActive(_flow.Page==DemoPage.Welcome);
            _lastPage=_flow.Page;
        }
        if(force || busy!=_lastBusy) {
            foreach(var field in new[]{_user,_password,_registerUser,_registerPassword,_confirm})field.SetInteractable(!busy);
            foreach(int button in new[]{0x12,0x23})RuntimeUI.Button(Id(button)).SetInteractable(!busy);
            _lastBusy=busy;
        }
        if(force || _lastMessage!=_flow.Message) {
            RuntimeUI.Text(StatusLabel.Value).SetText(_flow.Message);_lastMessage=_flow.Message;
        }
    }
    public override void OnDisable() {
        _live=false;_flow.Close();foreach(var subscription in _subscriptions)subscription.Dispose();_subscriptions.Clear();
    }
    public override void OnDestroy()=>OnDisable();
}
