#define NOMINMAX
#include "bakkesmod/plugin/bakkesmodplugin.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

static const float PI_F = 3.14159265f;
static const float TICK = 1.0f / 120.0f;
static const int STEPS = 6, GOALS = 5;
static const char* NAMES[STEPS] = {
    "1: Pitch only", "2: Yaw only", "3: Air roll only", "4: Pitch + yaw + roll",
    "5: Hold air roll LEFT, keep nose on target", "6: Hold air roll RIGHT, keep nose on target"};

struct V { float x, y, z; };
static float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
struct Basis { V f, r, u; };
static Basis MakeBasis(Rotator o) {
    const float k = PI_F / 32768.0f;
    float cp = cosf(o.Pitch * k), sp = sinf(o.Pitch * k), cy = cosf(o.Yaw * k), sy = sinf(o.Yaw * k);
    float cr = cosf(o.Roll * k), sr = sinf(o.Roll * k);
    return {{cp * cy, cp * sy, sp},
            {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp},
            {-(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp}};
}
static float Deg(float c) { return acosf(std::max(-1.0f, std::min(1.0f, c))) * 180.0f / PI_F; }
static int Units(float deg) { return (int)(deg * 65536.0f / 360.0f); }
static float Rand(float range) { return ((rand() / (float)RAND_MAX) * 2 - 1) * range; }

class AirRollTrainer : public BakkesMod::Plugin::BakkesModPlugin {
    bool active = false;
    int step = 0, unlocked = 0, done = 0;
    float held = 0, elapsed = 0, error = 180;
    Rotator target{0, 0, 0};
    ControllerInput shown;

    void NewTarget() {
        float p = 0, y = 0, r = 0;
        for (int i = 0; i < 20; i++) {
            if (step == 0) p = Rand(60);
            else if (step == 1) y = Rand(150);
            else if (step == 2) r = Rand(150);
            else if (step == 3) { p = Rand(45); y = Rand(120); r = Rand(120); }
            else { p = Rand(35); y = Rand(60); }
            if (fabsf(p) + fabsf(y) + fabsf(r) > 30) break;
        }
        target = Rotator(Units(p), Units(y), Units(r));
        held = 0;
    }
    void Start(int s) {
        if (!gameWrapper->IsInFreeplay()) { cvarManager->log("Open Freeplay first."); return; }
        step = std::max(0, std::min(s, unlocked));
        CarWrapper car = gameWrapper->GetLocalCar();
        if (car.IsNull()) return;
        car.SetRotation(Rotator(0, 0, 0));
        car.SetAngularVelocity(Vector(0, 0, 0), false);
        done = 0; elapsed = 0; active = true;
        NewTarget();
    }
    void OnInput(CarWrapper car, void* params) {
        if (!active || !params || car.IsNull() || !gameWrapper->IsInFreeplay()) return;
        CarWrapper mine = gameWrapper->GetLocalCar();
        if (mine.IsNull() || mine.memory_address != car.memory_address) return;
        ControllerInput* in = (ControllerInput*)params;
        if (step == 0) { in->Yaw = 0; in->Roll = 0; }
        if (step == 1) { in->Pitch = 0; in->Roll = 0; }
        if (step == 2) { in->Pitch = 0; in->Yaw = 0; }
        in->Jump = 0; in->ActivateBoost = 0; in->HoldingBoost = 0;
        shown = *in;

        car.SetLocation(Vector(0, 0, 900));
        car.SetVelocity(Vector(0, 0, 0));

        Basis a = MakeBasis(car.GetRotation()), b = MakeBasis(target);
        bool ok = true;
        if (step >= 4) {
            error = Deg(Dot(a.f, b.f));
            ok = step == 4 ? in->Roll < -0.5f : in->Roll > 0.5f;
        } else {
            error = Deg((Dot(a.f, b.f) + Dot(a.r, b.r) + Dot(a.u, b.u) - 1) / 2);
        }
        elapsed += TICK;
        float tol = cvarManager->getCvar("art_tolerance").getFloatValue();
        held = (ok && error <= tol) ? held + TICK : 0;
        if (held < cvarManager->getCvar("art_hold").getFloatValue()) return;
        if (++done < GOALS) { NewTarget(); return; }
        cvarManager->log("Step complete in " + std::to_string((int)elapsed) + " s");
        if (step == unlocked && unlocked < STEPS - 1) {
            unlocked++;
            std::ofstream(gameWrapper->GetDataFolder() / "airrolltrainer.txt") << unlocked;
        }
        if (step < STEPS - 1) Start(step + 1); else active = false;
    }
    void Line(CanvasWrapper& c, Vector from, V dir, float len) {
        Vector to(from.X + dir.x * len, from.Y + dir.y * len, from.Z + dir.z * len);
        c.DrawLine(c.Project(from), c.Project(to), 4.0f);
    }
    void Text(CanvasWrapper& c, int row, const std::string& s) {
        c.SetPosition(Vector2{60, 120 + row * 32});
        c.DrawString(s, 2.0f, 2.0f);
    }
    void Draw(CanvasWrapper c) {
        if (!active || !gameWrapper->IsInFreeplay()) return;
        CarWrapper car = gameWrapper->GetLocalCar();
        if (car.IsNull()) return;
        Vector at = car.GetLocation();
        Basis a = MakeBasis(car.GetRotation()), b = MakeBasis(target);
        c.SetColor(255, 255, 255, 255); Line(c, at, a.f, 250);
        c.SetColor(0, 255, 0, 255); Line(c, at, b.f, 350);
        if (step >= 2 && step <= 3) {
            c.SetColor(255, 255, 255, 255); Line(c, at, a.u, 150);
            c.SetColor(0, 160, 255, 255); Line(c, at, b.u, 220);
        }
        c.SetColor(255, 255, 0, 255);
        Text(c, 0, NAMES[step]);
        Text(c, 1, "Targets " + std::to_string(done) + "/" + std::to_string(GOALS) + "   Time " + std::to_string((int)elapsed) + " s");
        Text(c, 2, "Error " + std::to_string((int)error) + " deg   Held " + std::to_string((int)(held * 10)) + " tenths s");
        Text(c, 3, "Pitch " + std::to_string((int)(shown.Pitch * 100)) + "  Yaw " + std::to_string((int)(shown.Yaw * 100)) + "  Roll " + std::to_string((int)(shown.Roll * 100)));
        Text(c, 4, "Green = nose target, blue = roof target");
    }

public:
    void onLoad() override {
        cvarManager->registerCvar("art_tolerance", "10", "Allowed error in degrees", true, true, 3, true, 30);
        cvarManager->registerCvar("art_hold", "1", "Seconds to hold", true, true, 0.2f, true, 3);
        std::ifstream(gameWrapper->GetDataFolder() / "airrolltrainer.txt") >> unlocked;
        unlocked = std::max(0, std::min(unlocked, STEPS - 1));
        cvarManager->registerNotifier("art_start", [this](std::vector<std::string> args) {
            Start(args.size() > 1 ? atoi(args[1].c_str()) - 1 : unlocked);
        }, "Start: art_start [step 1-6]", PERMISSION_ALL);
        cvarManager->registerNotifier("art_stop", [this](std::vector<std::string>) { active = false; },
                                      "Stop trainer", PERMISSION_ALL);
        gameWrapper->HookEventWithCaller<CarWrapper>("Function TAGame.Car_TA.SetVehicleInput",
            [this](CarWrapper car, void* params, std::string) { OnInput(car, params); });
        gameWrapper->RegisterDrawable([this](CanvasWrapper c) { Draw(c); });
    }
    void onUnload() override {
        gameWrapper->UnhookEvent("Function TAGame.Car_TA.SetVehicleInput");
        gameWrapper->UnregisterDrawables();
    }
};

BAKKESMOD_PLUGIN(AirRollTrainer, "Air Roll Trainer", "1.0", PLUGINTYPE_FREEPLAY)
