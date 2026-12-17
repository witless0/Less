"""Integration coverage for deferred ECS commands, scoped tasks, saves and the C ABI."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


compiler = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[1]


with tempfile.TemporaryDirectory(prefix="less roadmap ") as temp:
    project = Path(temp)
    entry = project / "main.lss"
    output = project / "program.exe"

    def run(args, expected=0):
        result = subprocess.run(args, cwd=project, capture_output=True, timeout=90)
        assert result.returncode == expected, (result.returncode, expected, result.stdout + result.stderr)
        return result

    entry.write_text(r"""
import std.ecs;
import std.task as task;
import std.save as save;
import std.io as io;
import std.audio as audio;

int cleaned=0;
async Task<int> child() {
    defer cleaned += 1;
    await task.delay(60.0);
    return 0;
}
async Task<int> first() { await task.yieldNow(); return 3; }
async Task<string> second() { await task.yieldNow(); return "four"; }
struct Walk { int speed() const { return 3; } };
struct Drive { int speed() const { return 4; } };
struct Player {
    Walk walking;
    Drive driving;
    delegate walking.speed;
    delegate driving.speed as vehicleSpeed;
};
int main() {
    Player player;
    if player.speed()!=3 || player.vehicleSpeed()!=4 { return 9; }
    World world;
    World other;
    WorldCommands queued;
    ComponentStore<int> health;
    ComponentStore<int> shield;
    Entity a=world.create();
    Entity b=other.create();
    health.set(a, 7);
    shield.set(a, 2);
    shield.set(b, 9);
    int total = 0;
    health.eachJoined(shield, (Entity entity, int hp, int armor) -> { total += hp + armor; });
    if total != 9 { return 10; }
    queued.destroyLater(a);
    queued.destroyLater(a);
    queued.destroyLater(b);
    if !a.alive() || !health.contains(a) { return 1; }
    if queued.apply(world)!=1 || a.alive() || health.contains(a) { return 2; }
    if !b.alive() || queued.apply(other)!=1 || b.alive() { return 3; }
    task.scoped(child(), (Task<int>& job) -> { task.poll(); });
    if cleaned!=1 || task.poll() { return 4; }
    var pair = task.join(first(), second()).get();
    if pair.0 != 3 || pair.1 != "four" { return 11; }
    if task.join(task.yieldNow(), first()).get() != 3 ||
        task.join(second(), task.yieldNow()).get() != "four" { return 18; }
    var unfinished = task.join(child(), child());
    unfinished.start();
    if !task.poll() || !task.poll() || !task.poll() { return 14; }
    unfinished.cancel();
    if cleaned != 3 || task.poll() { return 15; }
    task.join(task.yieldNow(), task.yieldNow()).get();
    if !save.writeSave("slot.sav", 1, "first") { return 5; }
    if !save.writeSave("slot.sav", 2, "second\nline") { return 6; }
    var record=save.readSave("slot.sav", 2);
    if !record.ok || record.payload!="second\nline" { return 7; }
    if save.readSave("slot.sav", 1).ok || save.readSave("slot.sav", 2, 5).ok { return 8; }
    var raw = save.readSaveRecord("slot.sav");
    if !raw.ok || raw.version!=2 || raw.payload!=record.payload { return 12; }
    var upgraded = save.readMigrated("slot.sav", 3, (int oldVersion, string payload) -> {
        return SaveResult(oldVersion == 2, payload + "!");
    });
    if !upgraded.ok || upgraded.payload != "second\nline!" || save.readSaveRecord("slot.sav").version != 2 { return 16; }
    int migrations = 0;
    var keep = (int version, string payload) -> { migrations += 1; return SaveResult(true, payload); };
    if !save.readMigrated("slot.sav", 2, keep).ok || save.readMigrated("slot.sav", 1, keep).ok ||
        migrations != 0 { return 17; }
    io.writeText("slot.sav", "LESS-SAVE 02\nnot canonical");
    if save.readSaveRecord("slot.sav").ok { return 13; }
    bool limitDetected = false;
    catch(FileNotFound error) { return 25; };
    try { io.readTextChecked("slot.sav", 5); } catch(FileReadError error) {
        limitDetected = error.code == 223 && error.path == "slot.sav";
    }
    if !limitDetected { return 26; }
    io.remove("slot.sav");
    if audio.playWav("") || audio.playWav("absent.wav", true) { return 19; }
    audio.stop();

    Entity one = world.create();
    Entity two = world.create();
    Entity three = world.create();
    health.set(one, 1);
    health.set(two, 2);
    health.set(three, 3);
    if !health.remove(two) || health.get(three) != 3 || health.contains(two) { return 20; }
    Entity[] snapshot = health.entities();
    if snapshot.size() != 2 || !(snapshot[0] == one) || !(snapshot[1] == three) { return 21; }
    world.destroy(one);
    Entity recycled = world.create();
    if health.contains(one) || health.contains(recycled) { return 22; }
    health.set(recycled, 7);
    if health.get(three) != 3 || health.get(recycled) != 7 { return 23; }
    health.clear();
    if health.contains(three) || health.contains(recycled) { return 24; }
    return 0;
}
""", encoding="utf8")
    run([compiler, entry, "-I", root / "library", "-o", output, "--run"])
    print("PASS indexed ECS, task joins and cancellation, save versions, and WAV error handling", flush=True)

    run([compiler, root / "examples" / "save_errors.lss", "-I", root / "library", "-o", output])
    slot = project / "checked.sav"
    missing = run([output, slot])
    assert b"Starting a new game" in missing.stdout and b"Player level: 1" in missing.stdout
    assert not slot.exists()
    slot.write_bytes(b"LESS-SAVE 1\n12")
    assert b"Player level: 12" in run([output, slot]).stdout
    for damaged, message in [
        (b"bad header\n12", b"invalid save header"),
        (b"LESS-SAVE 2\n12", b"unsupported save version"),
        (b"LESS-SAVE 1\ncorrupt", b"invalid player level"),
    ]:
        slot.write_bytes(damaged)
        assert message in run([output, slot], expected=2).stdout
        assert slot.read_bytes() == damaged
    assert b"Cannot read" in run([output, project], expected=3).stdout
    print("PASS typed save errors for missing, valid, corrupt and unreadable saves", flush=True)

    if not shutil.which("clang") or not shutil.which("gcc"):
        print("SKIP C header generation and linking; clang and gcc are required")
    else:
        header = project / "foreign.h"
        header.write_text("""
typedef int Number;
typedef Number Score;
typedef const Score *ScoreView;
Score foreign_step(ScoreView value, Number offset);
Number foreign_default(void);
""", encoding="utf8")
        c_file = project / "foreign.c"
        c_file.write_text("""
#include "foreign.h"
int foreign_step(const int *value, int offset) { return *value + offset; }
int foreign_default(void) { return 3; }
""", encoding="utf8")
        obj = project / "foreign.o"
        run(["gcc", "-std=c11", "-c", c_file, "-o", obj])
        module = project / "foreign.lss"
        run([sys.executable, root / "tools" / "generate_c_bindings.py", header, module])
        assert "__foreign_step(" in module.read_text(encoding="utf8") and "as foreign_step;" in module.read_text(encoding="utf8")
        entry.write_text("""
import foreign as native;
int main() {
    int value = __foreign_default();
    return unsafe native.__foreign_step(&value, 4);
}
""", encoding="utf8")
        run([compiler, entry, "--link", obj, "-o", output, "--run"], expected=7)
        entry.write_text("import foreign as foreign; int main() { return __foreign_step(null, 4); }", encoding="utf8")
        result = run([compiler, entry, "--analyze-json"], expected=1)
        assert b"extern C calls with raw pointers require unsafe" in result.stdout
        header.write_text("int variadic(const char *text, ...);\n", encoding="utf8")
        result = run([sys.executable, root / "tools" / "generate_c_bindings.py", header, module], expected=1)
        assert b"unsupported signature" in result.stderr
        print("PASS generated C bindings, qualified and unqualified import, and native linking", flush=True)
