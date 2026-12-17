"""Driver checks, including native PE/COFF output and paths with shell metacharacters."""
from pathlib import Path
import json
import struct
import subprocess
import sys
import tempfile

compiler=Path(sys.argv[1]).resolve()
passed=0

def run(*args):
    return subprocess.run([str(compiler),*map(str,args)],capture_output=True,text=True,timeout=90)

def check(name,condition,result=None):
    global passed
    if not condition:
        raise AssertionError(name+"\n"+(result.stdout+result.stderr if result else ""))
    print("PASS "+name,flush=True)
    passed+=1

with tempfile.TemporaryDirectory(prefix="less cli & (test) ") as folder:
    folder=Path(folder)
    source=folder/"main.less"
    source.write_text("int main() { return 7; }",encoding="utf-8")
    output=folder/"output & (native).exe"
    result=run(source,"-o",output)
    check("native_path",result.returncode==0,result)
    data=output.read_bytes()
    offset=struct.unpack_from("<I",data,0x3C)[0]
    check("native_PE_x64",data[:2]==b"MZ" and data[offset:offset+4]==b"PE\0\0" and struct.unpack_from("<H",data,offset+4)[0]==0x8664)
    check("native_execution",subprocess.run([str(output)],timeout=10).returncode==7)
    result=run(source,"-Os","--lto","-o",output)
    check("size_lto_execution",result.returncode==0 and subprocess.run([str(output)],timeout=10).returncode==7,result)
    source.write_text("import values as values; int main() { return answer(); }",encoding="utf-8")
    values=folder/"values.les"
    values.write_text("export int answer() { return 7; }",encoding="utf-8")
    report=folder/"build-info.json"
    result=run(source,"--incremental","--emit-build-info",report,"-o",output)
    check("incremental_cold",result.returncode==0 and "Compiled native object" in result.stdout,result)
    cold=json.loads(report.read_text(encoding="utf8"))
    check("incremental_report_cold",cold["schemaVersion"]==1 and cold["cache"]=="miss" and
          all(cold[field]>=0 for field in ("preprocessMs","cacheLookupMs","compileMs","linkOrPublishMs")))
    result=run(source,"--incremental","--emit-build-info",report,"-o",output)
    check("incremental_hit",result.returncode==0 and "Reused native object" in result.stdout,result)
    warm=json.loads(report.read_text(encoding="utf8"))
    check("incremental_report_hit",warm["cache"]=="hit" and warm["compileMs"]==0)
    values.write_text("export int answer() { return 9; }",encoding="utf-8")
    result=run(source,"--incremental","-o",output)
    check("incremental_import_change",result.returncode==0 and "Compiled native object" in result.stdout and
          subprocess.run([str(output)],timeout=10).returncode==9,result)
    result=run(source,"--incremental","-O0","-o",output)
    check("incremental_flags_change",result.returncode==0 and "Compiled native object" in result.stdout,result)
    result=run(source,"--incremental","-o",output)
    check("incremental_reuses_previous_variant",result.returncode==0 and "Reused native object" in result.stdout,result)
    original=values.read_bytes()
    result=run(source,"--incremental","--emit-build-info",values,"-o",output)
    check("incremental_report_protects_import",result.returncode!=0 and values.read_bytes()==original,result)
    for variant in ("-O1","-Os"):
        result=run(source,"--incremental",variant,"-o",output)
        check("incremental_build_"+variant,result.returncode==0 and "Compiled native object" in result.stdout,result)
    cache=output.with_name(output.name+".less-cache")
    check("incremental_cache_is_bounded",len(list(cache.glob("entry-*.obj")))==4)
    result=run(source,"--incremental","-Os","-o",output)
    check("incremental_reuses_after_eviction",result.returncode==0 and "Reused native object" in result.stdout,result)
    unicode_output=folder/"Юникод 🚀"/"program.exe"
    result=run(source,"-o",unicode_output)
    check("native_unicode_output",result.returncode==0 and subprocess.run([unicode_output],timeout=10).returncode==9,result)
    result=run(source,"--incremental","-o",unicode_output)
    check("incremental_unicode_miss",result.returncode==0 and "Compiled native object" in result.stdout,result)
    result=run(source,"--incremental","-o",unicode_output)
    check("incremental_unicode_hit",result.returncode==0 and "Reused native object" in result.stdout,result)
    source.write_text("int main() { return 7; }",encoding="utf-8")
    result=run(source,"--tokens")
    check("tokens",result.returncode==0 and "1:1  int" in result.stdout,result)
    cpp=folder/"generated.cpp"
    result=run(source,"--emit-cpp",cpp)
    check("emit_cpp",result.returncode==0 and "ls_main" in cpp.read_text(),result)
    source.write_text("export int answer() { return 42; }",encoding="utf-8")
    obj=folder/"module.obj"
    result=run(source,"-c","-o",obj)
    check("object_COFF_x64",result.returncode==0 and struct.unpack_from("<H",obj.read_bytes())[0]==0x8664,result)
    result=run(source,"-c","--lto","-o",obj)
    check("object_lto_COFF_x64",result.returncode==0 and struct.unpack_from("<H",obj.read_bytes())[0]==0x8664,result)
    result=run(source,"--check")
    check("check_without_main",result.returncode==0,result)
    source.write_text("import cycle as cycle; int main() { return 0; }",encoding="utf-8")
    (folder/"cycle.les").write_text("import cycle as cycle;",encoding="utf-8")
    result=run(source,"--check")
    check("import_cycle",result.returncode!=0 and "cyclic module import" in result.stderr,result)
    result=run(source,"--not-an-option")
    check("unknown_option",result.returncode!=0 and "unknown option" in result.stderr,result)
    lss=folder/"mixed.lss"
    lss.write_text("import numbers as numbers; int main() { return sum(); }",encoding="utf-8")
    (folder/"numbers.les").write_text("import tail as tail; export int sum() { return tailValue()+4; }",encoding="utf-8")
    (folder/"tail.lss").write_text("export int tailValue() { return 3; }",encoding="utf-8")
    result=run(lss,"-o",output)
    check("lss_entry_and_mixed_imports",result.returncode==0 and subprocess.run([str(output)],timeout=10).returncode==7,result)
    graph=folder/"dependencies.json"
    result=run(lss,"--run","--emit-deps",graph,"-o",output)
    check("run_exit_status",result.returncode==7,result)
    modules=json.loads(graph.read_text(encoding="utf8"))["modules"]
    check("resolved_dependency_graph",[(m["name"],Path(m["path"]).suffix,m["imports"]) for m in modules] ==
          [("tail",".lss",[]),("numbers",".les",["tail"]),("__root",".lss",["numbers"])])
print(f"{passed} driver checks passed",flush=True)
