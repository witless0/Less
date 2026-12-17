"""Game foundation: test runner, coroutines, geometry, containers and native OS APIs."""
from pathlib import Path
import http.server
import subprocess
import sys
import tempfile
import threading
compiler = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[1]
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        data = 'Hello: мир'.encode()
        self.send_response(200)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)
    def log_message(self, *args): pass
server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
thread = threading.Thread(target=server.serve_forever, daemon=True)
thread.start()
source = r'''
import std.testing as testing;
import std.math as math;
import std.random;
import std.time as time;
import std.task as task;
import std.event;
import std.collections;
import std.list as list;
import std.pool as pool;
import std.ecs as ecs;
import std.vector;
import std.cframe;
import std.color;
import std.range as range;
import std.sequence as sequence;
import std.io as io;
import std.save as save;
import std.streams;
import std.http as http;
import std.system as system;
import std.window;
int receiverCalls=0;
class Meter {private int storage=0;int value {get -> storage;set(v){storage=v;}}};
Meter meter;
&Meter getMeter(){receiverCalls+=1;return meter;}
int eventTotal=0;
int destroyed=0;
int cleanup=0;
struct Failure {int code;};
class Resource {int value;Resource(int v){value=v;}~Resource(){destroyed+=1;}};
struct Movement {float x=0;void move(float delta){x+=delta;}float position() const{return x;}};
class Player {Movement movement;delegate movement;};
async Task<int> compute(int value){defer cleanup+=1;await task.delay(0.001);return value*2;}
async Task<string> ownedText(new string text){await task.delay(0.001);return text;}
async Task<void> pause(){await task.delay(0.001);return;}
async Task<void> failVoid() throws(Failure){await task.delay(0.001);throw Failure(12);}
async int combine(){var a=compute(3);var b=compute(4);a.start();b.start();return (await a)+(await b);}
async Task<int> failAsync() throws(Failure) {defer cleanup+=1;await task.delay(0.001);throw Failure(42);}
async Task<int> forwardAsync() throws(Failure) {return await failAsync();}
async int recoverAsync() {try {return await forwardAsync();}catch(Failure error){return error.code;}}
async int raceValue(int value, bool slow) {
    defer cleanup += 1;
    if slow { await task.delay(60.0); }
    return value;
}
async Task<int> network(){var response=await http.getAsync("http://127.0.0.1:PORT/");return response.ok()?0:1;}
void throwing() throws(Failure) {defer cleanup+=1;throw Failure(7);}
test "compound property" {getMeter().value+=7;testing.expectEqual(receiverCalls,1);meter.value*=3;meter.value^=2;testing.expectEqual(meter.value,441);meter.value/=3;testing.expectEqual(meter.value,147);}
test "math" {testing.expectNear(math.sin(math.pi/2),1);testing.expectEqual(math.clamp(12,0,10),10.0);testing.expectNear(math.degrees(math.radians(90)),90);}
test "random" {Random a(123);Random b(123);testing.expectEqual(a.nextU64(),b.nextU64());for i in 0..100 {long x=a.integer(-4,4);testing.expect(x>=-4&&x<=4);}testing.expect(!a.chance(0));testing.expect(a.chance(1));}
test "time" {Stopwatch timer;time.sleep(0.001);testing.expect(timer.elapsed()>0);testing.expect(time.unixMillis()>0);FrameClock clock(0.01);testing.expect(clock.tick()>=0);}
test "frame profiler keeps the last 120 samples" {
    FrameProfiler profiler;
    testing.expectEqual(profiler.stats().count, 0 as usize);
    testing.expect(!profiler.record(-1));
    for i in 1..122 { testing.expect(profiler.record(i as double)); }
    var stats = profiler.stats();
    testing.expectEqual(stats.count, 120 as usize);
    testing.expectNear(stats.meanSeconds, 61.5);
    testing.expectNear(stats.p95Seconds, 115.0);
    testing.expectNear(stats.maxSeconds, 121.0);
    profiler.reset();
    testing.expectEqual(profiler.stats().count, 0 as usize);
}
test "ecs plans dependencies and conflicting accesses" {
    ComponentStore<int> positions;
    ComponentStore<int> audio;
    SystemSpec[] systems;
    ComponentAccess[] reads = {positions.readAccess()};
    ComponentAccess[] writes = {positions.writeAccess()};
    ComponentAccess[] sound = {audio.writeAccess()};
    string[] afterPhysics = {"physics"};
    string[] afterInput = {"input"};
    string[] independent;
    systems.push(SystemSpec("render", reads, afterPhysics));
    systems.push(SystemSpec("input", writes, independent));
    systems.push(SystemSpec("audio", sound, independent));
    systems.push(SystemSpec("inspect", reads, independent));
    systems.push(SystemSpec("physics", writes, afterInput));
    systems.push(SystemSpec("observe", reads, independent));
    catch (SystemPlanError error) { testing.fail(error.reason); return; };
    var plan = ecs.planSystems(systems);
    testing.expectEqual(plan.length(), 4 as usize);
    testing.expectEqual(plan[0].systems.length(), 2 as usize);
    testing.expectEqual(plan[0].systems[0], 1 as usize);
    testing.expectEqual(plan[0].systems[1], 2 as usize);
    testing.expectEqual(plan[1].systems[0], 3 as usize);
    testing.expectEqual(plan[1].systems.length(), 2 as usize);
    testing.expectEqual(plan[1].systems[1], 5 as usize);
    testing.expectEqual(plan[2].systems[0], 4 as usize);
    testing.expectEqual(plan[3].systems[0], 0 as usize);
}
test "ecs rejects invalid dependency graphs" {
    SystemSpec[] systems;
    ComponentAccess[] none;
    string[] afterSecond = {"second"};
    string[] afterFirst = {"first"};
    string[] independent;
    systems.push(SystemSpec("blocked", none, afterFirst));
    systems.push(SystemSpec("first", none, afterSecond));
    try { ecs.planSystems(systems); testing.fail("missing dependency accepted"); }
    catch (SystemPlanError error) { testing.expectEqual(error.dependency, "second"); }
    systems.push(SystemSpec("second", none, afterFirst));
    try { ecs.planSystems(systems); testing.fail("cycle accepted"); }
    catch (SystemPlanError error) {
        testing.expectEqual(error.reason, "cyclic system dependencies");
        testing.expectEqual(error.system, "second");
        testing.expectEqual(error.dependency, "first");
    }
    systems.push(SystemSpec("first", none, independent));
    try { ecs.planSystems(systems); testing.fail("duplicate accepted"); }
    catch (SystemPlanError error) { testing.expectEqual(error.reason, "duplicate system name"); }
}
test "defer LIFO loops" {int x=0;{defer x+=1;defer x*=10;x=2;}testing.expectEqual(x,21);for i in 0..4 {defer x+=1;if i==0 {continue;}if i==2 {break;}}testing.expectEqual(x,24);}
test "defer typed error" {try {throwing();} catch(Failure e){testing.expectEqual(e.code,7);}testing.expectEqual(cleanup,1);}
test "async owned strings and void" {string original="before";var job=ownedText(original);original+="after";testing.expectEqual(job.get(),"before");pause().get();try {failVoid().get();}catch(Failure e){testing.expectEqual(e.code,12);}}
test "async scheduler" {testing.expectEqual(combine().get(),14);testing.expectEqual(cleanup,2);}
test "async typed errors" {testing.expectEqual(recoverAsync().get(),42);testing.expectEqual(cleanup,1);try {failAsync().get();}catch(Failure error){testing.expectEqual(error.code,42);}}
test "async cancellation" {var job=compute(7);job.start();task.poll();job.cancel();testing.expectEqual(cleanup,1);task.run();}
test "async group in input order" {
    Task<int>[] jobs;
    jobs.push(compute(3)); jobs.push(compute(4)); jobs.push(compute(5));
    var result = task.joinAll(jobs).get();
    testing.expectEqual(result.length(), 3 as usize);
    testing.expectEqual(result[0], 6); testing.expectEqual(result[1], 8); testing.expectEqual(result[2], 10);
    Task<void>[] signals;
    signals.push(task.yieldNow()); signals.push(task.yieldNow());
    task.joinAll(signals).get();
}
test "scoped task group cancels remaining children" {
    Task<int>[] jobs;
    jobs.push(raceValue(3, true));
    jobs.push(raceValue(7, false));
    task.scopedAll(jobs, (Task<int>[]& children) -> {
        testing.expectEqual(task.pollReady(2), 2 as usize);
        testing.expectEqual(children[1].get(), 7);
    });
    testing.expectEqual(cleanup, 2);
    testing.expect(!task.poll());
    Task<void>[] signals;
    signals.push(task.yieldNow());
    task.scopedAll(signals, (Task<void>[]& children) -> { children[0].get(); });
    testing.expect(!task.poll());
}
test "async group cancellation and bounded polling" {
    Task<int>[] jobs;
    jobs.push(compute(3)); jobs.push(compute(4));
    var group = task.joinAll(jobs);
    group.start();
    testing.expectEqual(task.pollReady(0), 0 as usize);
    testing.expectEqual(task.pollReady(3), 3 as usize);
    group.cancel();
    testing.expectEqual(cleanup, 2);
    task.run();
    testing.expect(!task.poll());
}
test "task race cancels the loser before returning" {
    var winner = task.race(raceValue(3, true), raceValue(7, false)).get();
    testing.expectEqual(winner, 7);
    testing.expectEqual(cleanup, 2);
    testing.expect(!task.poll());
    task.race(task.yieldNow(), task.delay(60.0)).get();
    testing.expect(!task.poll());
}
test "race keeps completion order for tasks already ready" {
    var left = raceValue(3, false);
    var right = raceValue(7, false);
    right.start();
    left.start();
    task.run();
    testing.expectEqual(task.race(left, right).get(), 7);
}
test "array race returns winner index and cancels remaining children" {
    Task<int>[] children;
    children.push(raceValue(3, true));
    children.push(raceValue(7, false));
    children.push(raceValue(1, true));
    catch (EmptyTaskGroup error) { testing.fail("unexpected empty race"); return; };
    var winner = task.raceAll(children).get();
    testing.expectEqual(winner.0, 1 as usize);
    testing.expectEqual(winner.1, 7);
    testing.expectEqual(cleanup, 3);
    Task<void>[] signals;
    signals.push(task.delay(60.0));
    signals.push(task.yieldNow());
    testing.expectEqual(task.raceAll(signals).get(), 1 as usize);
    testing.expect(!task.poll());
}
test "array race reports an empty group" {
    Task<int>[] empty;
    bool rejected = false;
    try { task.raceAll(empty).get(); }
    catch (EmptyTaskGroup error) { rejected = true; }
    testing.expect(rejected);
}
test "cancelling a race cancels both children" {
    var race = task.race(raceValue(3, true), raceValue(7, true));
    race.start();
    testing.expectEqual(task.pollReady(4), 4 as usize);
    race.cancel();
    testing.expectEqual(cleanup, 2);
    task.run();
    testing.expect(!task.poll());
}
test "task timeout returns ready results and cancels slow work" {
    var ready = raceValue(7, false);
    ready.start();
    task.run();
    catch (TaskTimeout error) { testing.fail("unexpected timeout"); return; };
    testing.expectEqual(task.withTimeout(ready, 0.0).get(), 7);
    testing.expectEqual(task.withTimeout(raceValue(7, false), 60.0).get(), 7);
    task.withTimeout(task.yieldNow(), 60.0).get();
    bool expired = false;
    try { task.withTimeout(raceValue(3, true), 0.001).get(); }
    catch (TaskTimeout error) { expired = error.seconds == 0.001; }
    testing.expect(expired);
    testing.expectEqual(cleanup, 3);
    expired = false;
    try { task.withTimeout(task.delay(60.0), 0.0).get(); }
    catch (TaskTimeout error) { expired = error.seconds == 0.0; }
    testing.expect(expired);
    testing.expect(!task.poll());
}
test "timeout convenience methods return fallback or completion" {
    testing.expectEqual(task.withTimeoutOr(raceValue(7, false), 60.0, -1).get(), 7);
    testing.expectEqual(task.withTimeoutOr(raceValue(7, true), 0.001, -1).get(), -1);
    testing.expect(task.completesWithin(task.yieldNow(), 60.0).get());
    testing.expect(!task.completesWithin(task.delay(60.0), 0.0).get());
    testing.expect(!task.poll());
}
test "event class payload is borrowed" {Resource resource(17);Signal<Resource> signal;signal.connect((Resource value)->{eventTotal+=value.value;});signal.emit(resource);testing.expectEqual(resource.value,17);testing.expectEqual(eventTotal,17);testing.expectEqual(destroyed,0);}
test "events" {Signal<int> signal;u64 id=signal.connect((int n)->{eventTotal+=n;});signal.once((int n)->{eventTotal+=n*10;});signal.emit(2);signal.emit(3);testing.expectEqual(eventTotal,25);testing.expect(signal.disconnect(id));testing.expectEqual(signal.size(),0 as usize);EventQueue<int> queue;queue.push(9);testing.expectEqual(queue.poll()??0,9);testing.expect(queue.poll()==null);}
test "list" {List<int> list;list.pushBack(2);list.pushFront(1);list.insert(2,3);testing.expectEqual(list.at(1),2);testing.expectEqual(list.removeAt(1),2);testing.expectEqual(list.popFront(),1);testing.expectEqual(list.popBack(),3);testing.expect(list.empty());}
test "queues" {Stack<int> stack;stack.push(1);stack.push(2);testing.expectEqual(stack.pop(),2);Queue<int> queue;queue.push(1);queue.push(2);testing.expectEqual(queue.pop(),1);Deque<int> deque;deque.pushFront(2);deque.pushBack(3);testing.expectEqual(deque.popBack(),3);PriorityQueue<int> heap;heap.push(2);heap.push(8);heap.push(4);testing.expectEqual(heap.pop(),8);testing.expectEqual(heap.peek(),4);}
test "sparse set and list iteration" {SparseSet<int> values;values.set(1000,7);values.set(3,9);values.remove(1000);testing.expectEqual(values.get(3),9);List<int> list;list.pushBack(3);list.pushBack(5);int sum=0;for value in list {sum+=value;}testing.expectEqual(sum,8);}
test "maps sets" {HashMap<string,int> map;map.set("key",7);testing.expectEqual(map.at("key"),7);testing.expect(map.remove("key"));HashSet<string> set;testing.expect(set.add("abc"));testing.expect(!set.add("abc"));testing.expect(set.contains("abc"));OrderedMap<int,int> ordered;ordered.set(2,3);testing.expectEqual(ordered.at(2),3);OrderedSet<int> sorted;sorted.add(9);sorted.add(2);testing.expectEqual(sorted.first(),2);testing.expectEqual(sorted.last(),9);}
test "bits ring" {BitSet bits(130);bits.set(129);bits.set(0);testing.expectEqual(bits.count(),2 as usize);testing.expect(bits.get(129));RingBuffer<int> ring(2);testing.expect(ring.push(1));testing.expect(ring.push(2));testing.expect(!ring.push(3));testing.expectEqual(ring.pop()??0,1);testing.expect(ring.push(3));testing.expectEqual(ring.pop()??0,2);testing.expectEqual(ring.pop()??0,3);testing.expect(ring.pop()==null);}
test "pool handles" {ObjectPool<int> pool;ObjectPool<int> other;var h=pool.acquire(7);testing.expectEqual(pool.get(h),7);testing.expect(!other.contains(h));testing.expect(pool.release(h));var next=pool.acquire(8);testing.expect(!pool.contains(h));testing.expect(pool.contains(next));testing.expect(!pool.release(h));}
test "ECS class callback snapshot" {World world;ComponentStore<Resource> resources;var entity=world.create();resources.set(entity,new Resource(13));resources.each((Entity e,Resource value)->{eventTotal+=value.value;});testing.expectEqual(eventTotal,13);testing.expectEqual(destroyed,1);world.destroy(entity);testing.expectEqual(destroyed,2);}
test "ECS lifetime" {World world;ComponentStore<Resource> resources;var entity=world.create();resources.set(entity,new Resource(7));testing.expectEqual(resources.get(entity).value,7);testing.expect(world.destroy(entity));testing.expect(!entity.alive());testing.expectEqual(resources.size(),0 as usize);testing.expectEqual(destroyed,1);var next=world.create();testing.expect(next.id!=entity.id);}
test "ECS world destruction" {ComponentStore<Resource> resources;{World world;var entity=world.create();resources.set(entity,new Resource(1));}testing.expectEqual(resources.size(),0 as usize);testing.expectEqual(destroyed,1);}
test "delegation" {Player player;player.move(3);player.move(4);testing.expectNear(player.position(),7);}
struct ResourceReader {int value;ResourceReader(new Resource resource){value=resource.value;}};
test "constructor and lambda new class parameters" {Resource resource(31);var copy=ResourceReader(resource);testing.expectEqual(copy.value,31);testing.expectEqual(resource.value,31);var f=(new Resource value)->value.value;testing.expectEqual(f(resource),31);testing.expectEqual(resource.value,31);}
test "class lambda borrow and owning sequence" {Resource resource(21);var f=(Resource value)->value.value;testing.expectEqual(f(resource),21);testing.expectEqual(resource.value,21);Resource[] values={new Resource(3),new Resource(8)};var sequence=Sequence<Resource>(values);var numbers=sequence.map<int>((Resource value)->value.value);testing.expectEqual(numbers.at(1),8);testing.expectEqual(values[0].value,3);}
test "vectors" {var a=Vector3<float>(1,0,0);var b=Vector3<float>(0,1,0);testing.expectEqual(a.cross(b),Vector3<float>(0,0,1));testing.expectNear(Vector3<float>(3,4,0).length(),5);testing.expectNear(Vector2<float>(3,4).unit().length(),1);}
test "CFrame inverse" {var a=CFrame(1,2,3)*CFrame.Angles(0.3f,0.7f,-0.2f);var p=Vector3<float>(4,5,6);testing.expect(a.PointToObjectSpace(a*p).distance(p)<0.0001f);testing.expect((a*a.Inverse()).FuzzyEq(CFrame()));var look=CFrame.lookAt(Vector3<float>(),Vector3<float>(0,0,-1));testing.expectNear(look.LookVector.z,-1);}
test "CFrame interpolation" {var a=CFrame();var b=CFrame.fromAxisAngle(Vector3<float>(0,1,0),math.pi as float);var middle=a.Lerp(b,0.5f);testing.expectNear(middle.RightVector.length(),1);testing.expectNear(a.AngleBetween(middle),math.pi/2,0.0001);testing.expect(a.Lerp(b,0).FuzzyEq(a));testing.expect(a.Lerp(b,1).FuzzyEq(b));}
test "CFrame Euler" {var a=CFrame.Angles(0.2f,0.4f,-0.3f);var angles=a.ToEulerAnglesXYZ();testing.expect(a.FuzzyEq(CFrame.Angles(angles.0,angles.1,angles.2)));var b=CFrame.fromOrientation(0.3f,-0.5f,0.6f);var xyz=b.ToOrientation();testing.expect(b.FuzzyEq(CFrame.fromOrientation(xyz.0,xyz.1,xyz.2)));}
test "CFrame rotation orders" {RotationOrder[] orders={RotationOrder.XYZ,RotationOrder.XZY,RotationOrder.YXZ,RotationOrder.YZX,RotationOrder.ZXY,RotationOrder.ZYX};for order in orders {var a=CFrame.fromEulerAngles(0.3f,-0.6f,0.7f,order);var angles=a.ToEulerAngles(order);testing.expect(a.FuzzyEq(CFrame.fromEulerAngles(angles.0,angles.1,angles.2,order),0.0001f));}var turn=CFrame.fromRotationBetweenVectors(Vector3<float>(1,0,0),Vector3<float>(-1,0,0));testing.expect((turn*Vector3<float>(1,0,0)).distance(Vector3<float>(-1,0,0))<0.0001f);}
test "color" {var red=Color.fromHSV(0,1,1);testing.expectEqual(red.toRGB24(),0xFF0000 as u32);var green=Color.fromRGB(0,255,0);var hsv=green.toHSV();testing.expectNear(hsv.0,1.0/3);testing.expectEqual(Color.fromHex(0x123456).toRGB24(),0x123456 as u32);}
test "lazy range" {long sum=0;for value in Range(5,0,-2){sum+=value;}testing.expectEqual(sum,9 as long);var range=Range(-5,6,2);testing.expectEqual(range.size(),6 as usize);testing.expectEqual(range.at(5),5 as long);}
test "sequence iteration and axis angle" {int[] values={1,2,3};var sequence=Sequence<int>(values);int sum=0;for value in sequence {sum+=value;}testing.expectEqual(sum,6);var frame=CFrame.Angles(2.5f,-0.7f,1.3f);var rotation=frame.ToAxisAngle();testing.expect(rotation.1>=0 && rotation.1<=math.pi+0.0001);testing.expect(frame.FuzzyEq(CFrame.fromAxisAngle(rotation.0,rotation.1),0.0001f));}
test "sequence" {int[] values={1,2,3,4};var seq=Sequence<int>(values);var filtered=seq.filter((int n)->n%2==0);testing.expectEqual(filtered.size(),2 as usize);testing.expectEqual(filtered.at(0),2);var mapped=seq.map<int>((int n)->n*3);testing.expectEqual(mapped.at(3),12);testing.expectEqual(seq.reduce<int>(0,(int a,int b)->a+b),10);testing.expect(seq.any((int n)->n==3));}
test "memory stream" {MemoryStream stream("abc");testing.expectEqual(stream.read(2),"ab");testing.expectEqual(stream.write("XY"),2 as usize);testing.expectEqual(stream.text(),"abXY");testing.expect(stream.seek(0));testing.expectEqual(stream.read(10),"abXY");testing.expect(stream.eof());}
test "bidirectional stream seek" {io.writeText("seek.txt","abcdef");FileStream file("seek.txt","r+b");testing.expect(file.seek(1,0));testing.expect(file.seek(2,1));testing.expectEqual(file.tell(),3 as long);file.write("Z");file.flush();testing.expect(file.seek(0,0));testing.expectEqual(file.read(6),"abcZef");file.close();io.remove("seek.txt");}
test "file IO" {var write=io.writeText("тест-file.txt","Привет\nworld");testing.expect(write.ok);var read=io.readText("тест-file.txt");testing.expect(read.ok);testing.expectEqual(read.text,"Привет\nworld");testing.expect(!io.readText("тест-file.txt",1).ok);FileStream stream("тест-file.txt","rb");testing.expect(stream.isOpen());testing.expectEqual(stream.readLine()??"","Привет");stream.close();testing.expect(io.remove("тест-file.txt"));}
test "async file IO" {
    string path = "async-file.txt";
    testing.expect(io.writeText(path, "content").ok);
    catch (FileReadError error) { testing.fail("unexpected " + error.path); return; };
    catch (FileNotFound error) { testing.fail("unexpected " + error.path); return; };
    var job = io.readTextAsync(path);
    path = "changed.txt";
    testing.expectEqual(job.get(), "content");
    bool limited = false;
    try { io.readTextAsync("async-file.txt", 1).get(); }
    catch (FileReadError error) { limited = error.code == 223; }
    testing.expect(limited);
    testing.expect(io.remove("async-file.txt"));
    bool missing = false;
    try { io.readTextAsync("async-file.txt").get(); }
    catch (FileNotFound error) { missing = error.path == "async-file.txt"; }
    testing.expect(missing);
}
test "async file write owns its arguments and reports failure" {
    string name = "async-write.txt";
    string content = "first";
    catch (FileWriteError error) { testing.fail("unexpected " + error.path); return; };
    var pending = io.writeTextAsync(name, content);
    name = "other.txt";
    content = "changed";
    pending.get();
    io.writeTextAsync("async-write.txt", " second", true).get();
    testing.expectEqual(io.readText("async-write.txt").text, "first second");
    testing.expect(io.remove("async-write.txt"));
    bool failed = false;
    try { io.writeTextAsync("nonexistent-directory/file.txt", "data").get(); }
    catch (FileWriteError error) { failed = error.path == "nonexistent-directory/file.txt"; }
    testing.expect(failed);
}
test "async saves share version and corruption rules" {
    string path = "async-slot.sav";
    catch (SaveWriteError error) { testing.fail(error.reason); return; };
    catch (FileNotFound error) { testing.fail(error.path); return; };
    catch (FileReadError error) { testing.fail(error.path); return; };
    catch (InvalidSave error) { testing.fail(error.reason); return; };
    save.writeSaveAsync(path, 2, "old").get();
    save.writeSaveAsync(path, 2, "new").get();
    testing.expectEqual(save.readSaveAsync(path, 2).get(), "new");
    bool rejectedWrite = false;
    try { save.writeSaveAsync(path, -1, "invalid").get(); }
    catch (SaveWriteError error) { rejectedWrite = error.path == path; }
    testing.expect(rejectedWrite);
    testing.expectEqual(save.readSaveAsync(path, 2).get(), "new");
    bool wrongVersion = false;
    try { save.readSaveAsync(path, 1).get(); }
    catch (InvalidSave error) { wrongVersion = error.reason == "unsupported save version"; }
    testing.expect(wrongVersion);
    testing.expect(io.remove(path));
}
test "system" {testing.expectEqual(system.platform(),"windows");testing.expect(system.processId()>0);testing.expect(system.currentDirectory().length()>0);testing.expect(system.arguments().length()>0);}
test "HTTP loopback" {var response=http.get("http://127.0.0.1:PORT/");testing.expect(response.ok());testing.expectEqual(response.status,200);testing.expectEqual(response.body,"Hello: мир");testing.expectEqual(network().get(),0);testing.expect(!http.get("ftp://127.0.0.1/").ok());}
test "hidden window" {var win=Window(64,64,"Less test: мир",false);testing.expect(win.isOpen());win.poll();win.clear(0,0,0);win.rect(1,1,20,20,255,0,0);testing.expectEqual(win.pixel(2,3),0xFF0000 as u32);win.circle(20,20,4,0,255,0);win.line(0,0,40,40,0,0,255);win.text(0,0,"Мир",255,255,255);win.present();testing.expectEqual(win.width(),64);win.close();testing.expect(!win.isOpen());}
class HiddenGame {
    private Window window;
    HiddenGame(int width) { window = Window(width, 48, "Hidden game", false); }
    int width() { window.poll(); return window.width(); }
};
test "window field initialized in a class constructor" {
    HiddenGame game(72);
    testing.expectEqual(game.width(), 72);
}
'''.replace('PORT',str(server.server_port))
try:
    with tempfile.TemporaryDirectory(prefix='less games ') as folder:
        folder=Path(folder)
        path=folder/'main.les'
        path.write_text(source,encoding='utf-8')
        result=subprocess.run([str(compiler),'test',str(path),'-I',str(root/'library'),'-o',str(folder/'tests.exe')],cwd=folder,capture_output=True,text=True,encoding='utf-8',timeout=180)
        print(result.stdout+result.stderr,flush=True)
        assert result.returncode==0
        negatives={
            'list_view_mutation':('import std.list as list;int main(){List<int> list;list.pushBack(1);&int value=list.at(0);list.popFront();return value;}', 'while borrowed'),
            'entity_view_mutation':('import std.ecs as ecs;struct P{int x;};int main(){World world;ComponentStore<P> store;var e=world.create();store.set(e,P(1));&P p=store.get(e);world.destroy(e);return p.x;}', 'while borrowed'),
            'borrow_chain':('const &int identity(const &int value){return value;} const &int bad(){int x=1;return identity(x);}int main(){return 0;}', 'cannot escape'),
            'async_missing_return':('import std.task as task;async Task<int> bad(){await task.delay(0);}int main(){return 0;}', 'control reaches end'),
            'task_borrowed_payload':('import std.task as task; async Task<int[..]> bad(){int[] values={1};return values[0..1];}int main(){return 0;}', 'Task payload must own'),
            'task_borrowed_aggregate':('import std.task as task; struct View{int[..] values;};async Task<int> bad(View view){return 0;}int main(){return 0;}', 'async parameters must own'),
            'task_consumed':('import std.task as task;async Task<int> job(){return 1;}int main(){var task=job();task.get();return task.get();}', 'moved value'),
            'defer_return':('int main(){defer {return;}return 0;}','defer cannot return'),
            'await_sync':('import std.task as task; int main(){await task.delay(0);return 0;}','await requires an async'),
            'async_borrow':('import std.task as task; async Task<int> work(string value){return 0;} int main(){return 0;}','async parameters must own'),
            'await_number':('import std.task as task; async Task<int> work(){return await 1;} int main(){return 0;}','await requires Task'),
            'event_escape':('import std.event; int main(){int x=0;Signal<int> signal;signal.connect((int value)->{x+=value;});return 0;}', 'escaping callbacks cannot borrow'),
            'async_unhandled':('import std.task as task; struct E{};async Task<int> f() throws(E){throw E();} async Task<int> g(){return await f();}int main(){return 0;}', 'await requires a matching catch'),
            'delegate_unknown':('struct A {delegate missing;}; int main(){return 0;}','unknown field'),
        }
        for name,(text,message) in negatives.items():
            path.write_text(text,encoding='utf-8')
            result=subprocess.run([str(compiler),str(path),'-I',str(root/'library'),'--check'],cwd=folder,capture_output=True,text=True,encoding='utf-8',timeout=90)
            assert result.returncode!=0 and message in result.stderr,(name,result.stdout,result.stderr)
            print('PASS '+name,flush=True)
        path.write_text('import std.testing as testing; test "fails"{testing.expect(false);} test "still runs"{testing.expect(true);}',encoding='utf-8')
        result=subprocess.run([str(compiler),'test',str(path),'-I',str(root/'library'),'-o',str(folder/'negative.exe')],cwd=folder,capture_output=True,text=True,encoding='utf-8',timeout=90)
        assert result.returncode!=0 and 'FAIL "fails"' in result.stdout and 'PASS "still runs"' in result.stdout,result.stdout+result.stderr
        print('PASS failure isolation',flush=True)
        path.write_text('int main(){return 0;} test "excluded"{unknown();}',encoding='utf-8')
        result=subprocess.run([str(compiler),str(path),'--check'],cwd=folder,capture_output=True,text=True,timeout=90)
        assert result.returncode==0,result.stderr
        print('PASS ordinary builds exclude test bodies',flush=True)
        path.write_text('int doubleIt(int x){if x>0{return x*2;}return 0;} int main(){return doubleIt(0);}',encoding='utf-8')
        ir=folder/'main.ir'
        result=subprocess.run([str(compiler),str(path),'--emit-ir',str(ir)],capture_output=True,text=True,timeout=90)
        assert result.returncode==0,result.stderr
        text=ir.read_text();assert 'less.ir 1' in text and 'branch' in text and 'call' in text
        print('PASS typed control-flow IR',flush=True)
finally:
    server.shutdown()
    server.server_close()
    thread.join(timeout=5)

