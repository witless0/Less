"""Regression tests for the self-hosted standard-library implementations."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
compiler=Path(sys.argv[1]).resolve()
source=r'''
import std.testing as testing;
import std.math;
import std.random as random;
import std.hash as hash;
import std.list as list;
import std.collections;
import std.pool as pool;
import std.event;
import std.ecs;
import std.range;
import std.sequence;
import std.streams;
import std.io;
import std.memory as memory;
import std.task;
int destroyed=0;
int calls=0;
class Owned {int value;Owned(int n){value=n;}~Owned(){destroyed+=1;}};
Signal<int> nested;
u64 removedConnection=0;
test "SplitMix64 golden stream" {
    Random random(0);
    testing.expectEqual(random.nextU64(),0xE220A8397B1DCDAF as u64);
    testing.expectEqual(random.nextU64(),0x6E789E6AA1B965F4 as u64);
    testing.expectEqual(random.nextU64(),0x06C45D188009454F as u64);
    random.seed(0);testing.expectEqual(random.nextU64(),0xE220A8397B1DCDAF as u64);
}
test "random extremes and owning shuffle" {
    Random random(123);
    for i in 0..1000 {long n=random.integer(-9223372036854775807-1,9223372036854775807);testing.expect(n==n);double x=random.number();testing.expect(x>=0 && x<1);}
    testing.expectEqual(random.integer(17,17),17 as long);
    Owned[] values={new Owned(1),new Owned(2),new Owned(3)};
    random.shuffle(values);int sum=0;for value in values{sum+=value.value;}testing.expectEqual(sum,6);
}
test "owned linked nodes" {
    {List<Owned> list;list.pushBack(new Owned(1));list.pushFront(new Owned(2));list.insert(1,new Owned(3));
     testing.expectEqual(list.at(1).value,3);var taken=list.removeAt(1);testing.expectEqual(taken.value,3);
     testing.expectEqual(list.size(),2 as usize);testing.expectEqual(destroyed,0);list.clear();testing.expectEqual(destroyed,2);}
    testing.expectEqual(destroyed,3);
}
test "linked list copies rebuild ownership" {
    List<int> a;a.pushBack(1);a.pushBack(2);var b=memory.copy(a);{&int first=b.at(0);first=9;}
    testing.expectEqual(a.at(0),1);testing.expectEqual(b.at(0),9);a.clear();testing.expectEqual(b.popBack(),2);
}
test "deque growth and wrap with owners" {
    Deque<Owned> queue;
    for i in 0..80{queue.pushBack(new Owned(i));}
    for i in 0..40{var value=queue.popFront();testing.expectEqual(value.value,i);}
    for i in 80..160{queue.pushBack(new Owned(i));}
    for i in 40..160{var value=queue.popFront();testing.expectEqual(value.value,i);}
    testing.expect(queue.empty());testing.expectEqual(destroyed,160);
}
test "binary heap ordering" {
    PriorityQueue<int> heap;Random random(4);for i in 0..1000{heap.push(random.integer(-500,500) as int);}
    int previous=1000;while !heap.empty(){int value=heap.pop();testing.expect(value<=previous);previous=value;}
}
test "hash growth tombstones and updates" {
    HashMap<string,int> map;
    for i in 0..500{map.set("key"+(i as string),i);}
    for i in 0..500{testing.expectEqual(map.at("key"+(i as string)),i);}
    for i in 0..250{testing.expect(map.remove("key"+(i as string)));}
    for i in 250..750{map.set("key"+(i as string),i*2);}
    testing.expectEqual(map.size(),500 as usize);
    for i in 0..250{testing.expect(!map.contains("key"+(i as string)));}
    for i in 250..750{testing.expectEqual(map.at("key"+(i as string)),i*2);}
    map.clear();testing.expectEqual(map.size(),0 as usize);map.set("again",7);testing.expectEqual(map.at("again"),7);
}
test "hash equality signed zero and FNV bytes" {
    HashMap<double,int> map;map.set(0.0,7);testing.expectEqual(map.at(-0.0),7);
    map.set(-0.0,9);testing.expectEqual(map.size(),1 as usize);testing.expectEqual(map.at(0.0),9);
    testing.expectEqual(hash.hashValue("hello"),0xA430D84680AABD0B as u64);
}
test "hash map owns resources" {
    HashMap<string,Owned> map;map.set("x",new Owned(1));map.set("x",new Owned(2));testing.expectEqual(destroyed,1);
    testing.expectEqual(map.at("x").value,2);map.remove("x");testing.expectEqual(destroyed,2);
}
test "ordered insertion and duplicates" {
    OrderedSet<int> set;for i in 0..100{set.add(99-i);}testing.expectEqual(set.first(),0);testing.expectEqual(set.last(),99);
    testing.expect(!set.add(50));set.remove(0);set.remove(99);testing.expectEqual(set.first(),1);testing.expectEqual(set.last(),98);
}
test "ring rejects full and releases removed owners" {
    RingBuffer<Owned> ring(2);testing.expect(ring.push(new Owned(1)));testing.expect(ring.push(new Owned(2)));
    {var value=ring.pop();testing.expect(value!=null);}testing.expectEqual(destroyed,1);
    ring.clear();testing.expectEqual(destroyed,2);testing.expect(ring.pop()==null);
    RingBuffer<int> zero(0);testing.expect(!zero.push(7));testing.expect(zero.pop()==null);
}
test "sparse swap removal" {
    SparseSet<int> set;set.set(100,1);set.set(5,2);set.set(900,3);set.remove(5);
    testing.expectEqual(set.get(900),3);testing.expect(!set.contains(5));set.set(5,4);testing.expectEqual(set.get(5),4);
}
test "pool clear invalidates every generation" {
    ObjectPool<Owned> pool;var a=pool.acquire(new Owned(1));var b=pool.acquire(new Owned(2));
    pool.clear();testing.expectEqual(destroyed,2);testing.expect(!pool.contains(a));testing.expect(!pool.contains(b));
    var c=pool.acquire(new Owned(3));testing.expect(pool.contains(c));testing.expect(!pool.release(a));
}
test "signal reentry once removal and additions" {
    nested.once((int n)->{calls+=10;nested.emit(n+1);});
    nested.connect((int n)->{calls+=1;});nested.emit(1);testing.expectEqual(calls,12);
    nested.clear();calls=0;
    nested.connect((int n)->{calls+=1;nested.disconnect(removedConnection);nested.connect((int x)->{calls+=100;});});
    removedConnection=nested.connect((int n)->{calls+=10;});nested.emit(1);testing.expectEqual(calls,1);
    nested.emit(1);testing.expectEqual(calls,102);
}
test "signal owns closure captures" {
    {Owned resource(9);Signal<int> signal;signal.connect([new resource](int n)->{calls+=resource.value*n;});signal.emit(2);testing.expectEqual(calls,18);signal.clear();}
}
test "ecs worlds and stores have independent lifetimes" {
    ComponentStore<Owned> store;Entity stale;
    {World first;World second;var a=first.create();var b=second.create();stale=a;
     store.set(a,new Owned(1));store.set(b,new Owned(2));testing.expect(!first.destroy(b));first.destroy(a);
     testing.expectEqual(destroyed,1);testing.expect(store.contains(b));var next=first.create();testing.expect(next.id!=a.id);}
    testing.expect(!stale.alive());testing.expectEqual(store.size(),0 as usize);testing.expectEqual(destroyed,2);
    {World third;testing.expect(!third.alive(stale));ComponentStore<int> temporary;temporary.set(third.create(),8);}
}
test "ecs callback can destroy current entity" {
    World world;ComponentStore<Owned> store;store.set(world.create(),new Owned(4));store.set(world.create(),new Owned(7));
    # Mutating callbacks must explicitly borrow through a free function/global or
    # capture the local world for this synchronous, nonpersistent callback.
    store.each((Entity e,Owned value)->{calls+=value.value;world.destroy(e);});
    testing.expectEqual(calls,11);testing.expectEqual(store.size(),0 as usize);testing.expectEqual(destroyed,4);
}
test "ranges across signed boundary" {
    Range a(-9223372036854775807-1,9223372036854775807,9223372036854775807);
    testing.expectEqual(a.size(),3 as usize);testing.expectEqual(a.at(2),9223372036854775806 as long);
    Range b(9223372036854775807,-9223372036854775807-1,-9223372036854775807-1);
    testing.expectEqual(b.size(),2 as usize);testing.expectEqual(b.at(1),-1 as long);
    Range empty(2,1);testing.expectEqual(empty.size(),0 as usize);
}
test "owning sequence transformations" {
    Owned[] values={new Owned(1),new Owned(2),new Owned(3)};var seq=Sequence<Owned>(values);
    var tail=seq.skip(1);var reverse=seq.reversed();var head=seq.take(2);
    testing.expectEqual(tail.at(0).value,2);testing.expectEqual(reverse.at(0).value,3);testing.expectEqual(head.size(),2 as usize);
    var copy=seq.toArray();testing.expectEqual(copy[0].value,1);
    testing.expect(seq.all((Owned v)->v.value>0));testing.expect(!seq.any((Owned v)->v.value==9));
}
test "memory stream binary overwrites" {
    MemoryStream stream("a\\0bc");stream.seek(1);stream.write("XY");testing.expectEqual(stream.text(),"aXYc");
    stream.seek(0);testing.expectEqual(stream.read(2),"aX");stream.seek(4);stream.write("z");testing.expectEqual(stream.text(),"aXYcz");
    testing.expect(!stream.seek(6));stream.clear();testing.expect(stream.eof());
}
test "Less allocator alignment and zero count" {
    unsafe {void* zero=memory.allocateBytes(0);testing.expect(zero==null);
        void* p=memory.allocateBytes(17,128);testing.expect(p!=null);testing.expect((p as usize)%128==0);memory.deallocateBytes(p);
        int* none=memory.allocate<int>(0);testing.expect(none==null);
    }
}
'''
# Keep binary string literals as source escape sequences (not a literal NUL).
source=source.replace('"a\\\\0bc"','"a\\0bc"')
with tempfile.TemporaryDirectory(prefix='less std source ') as folder:
    folder=Path(folder);path=folder/'main.les';path.write_text(source,encoding='utf-8');out=folder/'tests.exe'
    result=subprocess.run([str(compiler),'test',str(path),'-I',str(root/'library'),'-o',str(out)],cwd=folder,capture_output=True,text=True,encoding='utf-8',timeout=180)
    print(result.stdout+result.stderr,flush=True)
    if result.returncode:sys.exit(1)
    cpp=folder/'main.cpp'
    result=subprocess.run([str(compiler),str(path),'-I',str(root/'library'),'--emit-cpp',str(cpp)],capture_output=True,text=True,encoding='utf-8',timeout=60)
    assert result.returncode==0,result.stderr
    text=cpp.read_text()
    for module in ('collections','list','pool','ecs','event','sequence','range','random','math','time','streams','io','http','system','window','testing'):
        assert f'less_game::{module}::' not in text, f'public native implementation leaked: {module}'
    print('PASS public modules generate Less implementations rather than native aliases')


    negatives = {
        'pool identity cannot be copied': 'import std.pool as pool;import std.memory as memory;int main(){ObjectPool<int> value;var other=memory.copy(value);return 0;}',
        'signal identity cannot be copied': 'import std.event;import std.memory as memory;int main(){Signal<int> value;var other=memory.copy(value);return 0;}',
        'world identity cannot be copied': 'import std.ecs;import std.memory as memory;int main(){World value;var other=memory.copy(value);return 0;}',
        'component store identity cannot be copied': 'import std.ecs;import std.memory as memory;int main(){ComponentStore<int> value;var other=memory.copy(value);return 0;}',
        'worker cannot borrow a local': 'import std.internal.core as core;int main(){int value=7;var work=core.___background<int>(()->value);return 0;}',
        'void pointer return needs a value': 'void* invalid(){return;}int main(){return 0;}',
    }
    for name, code in negatives.items():
        path.write_text(code,encoding='utf-8')
        result=subprocess.run([str(compiler),str(path),'-I',str(root/'library'),'--check'],capture_output=True,text=True,encoding='utf-8',timeout=90)
        assert result.returncode!=0,(name,result.stdout,result.stderr)
        assert ('private' in result.stderr if 'identity' in name else 'cannot borrow' in result.stderr if 'worker' in name else 'must return a value' in result.stderr), (name,result.stderr)
        print('PASS '+name,flush=True)
