"""Run python3 trackball_memory.py in the Codespace root, then follow the printed instructions."""
from pathlib import Path
import subprocess as sp, sys, re, json, os, collections, time

BASE='0212739d7ed05a0be3c26b6527a2758ed983fa1c'
BRANCH='diagnostic-v2-memory'
REPO='crime-mastr-gogo/15-button-configuration'
BOARD=Path('boards/arm/efogtech_trackball_0')
CMAKE=BOARD/'CMakeLists.txt'
PROBE=BOARD/'memory_report.py'
OUT=Path('trackball-memory.txt')
PREFIX='TBV2_MEM|'
HOOK=r'''
# Diagnostic branch only. Read the finished ELF without changing compiler flags.
if("$ENV{GITHUB_REF}" STREQUAL "refs/heads/diagnostic-v2-memory")
    add_custom_target(trackball_memory_report ALL
        COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/memory_report.py"
            --measure "${CMAKE_BINARY_DIR}/zephyr/zmk.elf" "${CMAKE_NM}"
        DEPENDS "${CMAKE_BINARY_DIR}/zephyr/zmk.elf"
        VERBATIM)
endif()
'''

def run(*args):
    return sp.check_output(args,text=True,errors='replace').strip()

def check(cond,msg):
    if not cond: raise SystemExit('Stopped. '+msg)

def measure(path,nm):
    elf=Path(path)
    lines=['BEGIN', 'Revision '+os.environ.get('GITHUB_SHA','local')]
    directory=elf.parent
    conf=(directory/'.config').read_text()
    wanted=r'CONFIG_(?:USB_CDC_ACM_LOG_LEVEL_OFF|SHELL_PRINTF_BUFF_SIZE|SHELL_METAKEYS|DEBUG_INFO|SIZE_OPTIMIZATIONS|SPEED_OPTIMIZATIONS|LOG_MAX_LEVEL|NVS_LOOKUP_CACHE_SIZE|BT_MAX_CONN|BT_MAX_PAIRED|HEAP_MEM_POOL_SIZE|.*STACK_SIZE|ZMK_SHELL_RELAY_OVERFLOW_HEAP_SIZE|ZMK_RUNTIME_CONFIG_MAX_PARAMS|ZMK_RUNTIME_CONFIG_MAX_CACHED_VALUES|ZMK_SETTINGS_SAVE_DEBOUNCE|ZIP_RRL_SETTINGS_SAVE_DELAY)'
    lines+=['Effective build settings']
    for line in conf.splitlines():
        if re.fullmatch(wanted+r'=(?:[yn]|[0-9]+|0x[0-9a-fA-F]+)',line) or re.fullmatch('# '+wanted+' is not set',line): lines.append(line)
    rows=[]
    for line in run(nm or 'arm-zephyr-eabi-nm','-S','--size-sort','--defined-only',elf).splitlines():
        parts=line.split()
        if len(parts)!=4: continue
        addr,size,kind,name=parts
        if kind.upper() not in ('B','D','T','R','V','W','S','G'):continue
        if not re.fullmatch(r'[A-Za-z0-9_.$]+',name):continue
        ident=int(addr,16)
        if 0x1000<=ident<0x6c000:region='FLASH'
        elif 0x20000000<=ident<0x20020000:region='RAM'
        else: continue
        rows.append((int(size,16),region,kind,name))
    for region in ('FLASH','RAM'):
        ranked=sorted([x for x in rows if x[1]==region],reverse=True)
        lines.append(region+' largest symbols, bytes and nm type')
        lines.extend(f'{n:7} {k} {name}' for n,_,k,name in ranked[:75])
    lines.append('Custom symbols, including smaller entries')
    for n,region,k,name in sorted(rows,reverse=True):
        if re.search(r'trackball|sensitivity|drag_lock|vibration|led_toggle|report_count|caps_macro|scroll_mode|device_confirmation|zaf_|p2sm_|zrc_',name):
            lines.append(f'{region} {n:7} {k} {name}')
    maps=[directory/'zephyr.map',directory/'zmk.map']
    mp=next((p for p in maps if p.exists()),None)
    if mp:
        text=mp.read_text(errors='replace').split('Linker script and memory map')[-1]
        totals=collections.Counter()
        for line in text.splitlines():
            m=re.match(r'^\s+(?:\S+\s+)?(0x[\da-fA-F]+)\s+(0x[\da-fA-F]+)\s+(.+?\.o\)?)\s*$',line)
            if not m:continue
            a,n=int(m[1],16),int(m[2],16)
            if not n: continue
            if 0x1000<=a<0x6c000:region='FLASH'
            elif 0x20000000<=a<0x20020000:region='RAM'
            else:continue
            name=m[3].split('/')[-1]
            if re.fullmatch(r'[A-Za-z0-9_.()+-]+',name):totals[region,name]+=n
        lines.append('Map input sections grouped by object basename, approximate bytes')
        for (region,name),n in sorted(totals.items(),key=lambda x:(x[0][0],-x[1])):
            lines.append(f'{region} {n:7} {name}')
        if not totals:lines.append('No recognised object rows')
    else:lines.append('Final map unavailable. Use symbol rankings.')
    lines.append('END')
    for line in lines:print(PREFIX+line,flush=True)

def install():
    check(CMAKE.exists(),'Run from the configuration repository root.')
    check(not run('git','status','--porcelain','--untracked-files=no'),'Tracked changes present.')
    for ref in ('HEAD','main','trackball-tested-0212739','firmware-v2-refactor'):
        check(run('git','rev-parse',ref+'^{commit}')==BASE,ref+' differs from tested firmware.')
    check(not PROBE.exists() and 'trackball_memory_report' not in CMAKE.read_text(),'Diagnostic files already exist.')
    run('git','switch','-c',BRANCH,BASE)
    PROBE.write_bytes(Path(__file__).read_bytes())
    with CMAKE.open('a') as f: f.write(HOOK)
    run('git','add','--',CMAKE,PROBE)
    run('git','diff','--cached','--check')
    print(run('git','commit','-m','Diagnostic only: rank linked flash and RAM use','--',CMAKE,PROBE))
    print('Local diagnostic commit ready. No firmware settings changed.')

def collect():
    sha=run('git','rev-parse',BRANCH)
    def gh(*a):return run('gh','run',*a,'--repo',REPO)
    for _ in range(30):
        jobs=json.loads(gh('list','--workflow','build.yml','--branch',BRANCH,'--commit',sha,'--json','databaseId,url,status,conclusion'))
        if jobs:break
        time.sleep(4)
    check(jobs,'Build not found. Retry python3 trackball_memory.py --collect after the build starts.')
    job=jobs[0]
    print(job['url'],flush=True)
    ident=str(job['databaseId'])
    if job['status']!='completed':
        print('Waiting for the diagnostic build...',flush=True)
        for _ in range(120):
            time.sleep(10)
            job=json.loads(gh('view',ident,'--json','status,conclusion'))
            if job['status']=='completed':break
    check(job['conclusion']=='success','Check the build link above. If still running, retry --collect later.')
    log=gh('view',ident,'--log')
    report=[line.split(PREFIX,1)[1].strip() for line in log.splitlines() if PREFIX in line]
    check(report and report[0]=='BEGIN' and report[-1]=='END' and 'Revision '+sha in report,'No complete diagnostic report. Do not upload raw logs.')
    totals=re.findall(r'(?:FLASH|RAM):\s+\d+\s+B\s+\d+\s+KB\s+[0-9.]+%',log)
    with OUT.open('x') as f:f.write('\n'.join(['Baseline '+BASE]+totals+report)+'\n')
    print(*totals,sep='\n')
    print('Ready. Share only',OUT)

if __name__=='__main__':
    if len(sys.argv)==1:install()
    elif sys.argv[1]=='--collect':collect()
    elif sys.argv[1]=='--measure':measure(*sys.argv[2:])
    else:raise SystemExit('Unknown option')
