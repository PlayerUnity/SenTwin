namespace MockAccountDemo;

// Local deterministic demonstration. No accounts, credentials, networking or
// authentication are stored. Password arguments are used only for validation.
public enum DemoPage { Login, Register, Welcome }
public enum DemoPhase { Idle, Validating, Submitting, Success, Error }
public sealed class MockAccountFlow
{
    public DemoPage Page { get; private set; }
    public DemoPhase Phase { get; private set; }
    public string Message { get; private set; } = "Simulation only. Never enter real credentials.";
    public ulong Generation { get; private set; } = 1;
    public int RequestCount { get; private set; }
    private bool _open = true;
    private float _elapsed;
    private string _outcome = "success"; // Scenario only, never a username/password.
    public void Open(DemoPage page) {
        Generation++; _open = true; Page = page; Phase = DemoPhase.Idle; _elapsed = 0;
        Message = "Simulation only. Username fail = error; cancel = cancelled; anything else = success.";
    }
    public bool Submit(string username, string password, string confirmation) {
        if (!_open || Page == DemoPage.Welcome || Phase == DemoPhase.Submitting) return false;
        Phase = DemoPhase.Validating;
        if (string.IsNullOrWhiteSpace(username) || string.IsNullOrEmpty(password)) return Error("Username and password are required.");
        if (Page == DemoPage.Register && password != confirmation) return Error("The two passwords do not match.");
        _outcome = username.Trim().Equals("fail",System.StringComparison.OrdinalIgnoreCase) ? "fail" :
            username.Trim().Equals("cancel",System.StringComparison.OrdinalIgnoreCase) ? "cancel" : "success";
        Phase = DemoPhase.Submitting; Message = "Simulating request..."; _elapsed = 0; RequestCount++; return true;
    }
    private bool Error(string message) { Phase = DemoPhase.Error; Message = message; return false; }
    public void Edited() {
        if(!_open || Phase==DemoPhase.Submitting || Page==DemoPage.Welcome)return;
        Phase=DemoPhase.Idle;Message="Input changed. Ready to submit (simulation only).";
    }
    public void Advance(float deltaSeconds) {
        if (!_open || Phase != DemoPhase.Submitting || !float.IsFinite(deltaSeconds)) return;
        _elapsed += System.Math.Clamp(deltaSeconds,0,0.25f);
        if (_elapsed >= 1.25f) Complete(Generation);
    }
    public bool Complete(ulong generation) {
        if (!_open || generation != Generation || Phase != DemoPhase.Submitting) return false;
        if (_outcome == "cancel") { Cancel(); return true; }
        if (_outcome == "fail") { Error("Simulated request failed. No authentication was attempted."); return true; }
        Phase = DemoPhase.Success; Page = DemoPage.Welcome; Message = "Welcome! Simulation succeeded. No account was created."; return true;
    }
    public void Cancel() { Generation++; Phase = DemoPhase.Idle; Message = "Simulation cancelled."; _elapsed = 0; }
    public void Close() { Cancel(); _open = false; }
}
