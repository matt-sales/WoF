"""Audit the native executable format and its Windows XP-era API imports."""
from pathlib import Path
import argparse
import json
import platform
import struct

# Explicitly bounded to APIs available on the compatibility target. Dynamic
# system msvcrt.dll math entry points are documented in NATIVE_DESIGN.md.
APIS={
 'KERNEL32.DLL':set('GetCurrentProcessId GetFileSize FlushFileBuffers SetEndOfFile CreateDirectoryA LocalFree GetProcessHeap Sleep ExitProcess GetLocalTime GetModuleFileNameA HeapFree GetProcAddress LoadLibraryA lstrcmpA lstrcpyA HeapAlloc GetLastError CloseHandle WriteFile SetFilePointer GetCommandLineA ReadFile GetFileAttributesExA CreateFileA GetModuleHandleA'.split()),
 'SHELL32.DLL':{'SHGetFolderPathA'},
 'ADVAPI32.DLL':{'ConvertStringSecurityDescriptorToSecurityDescriptorA'},
 'USER32.DLL':set('UpdateWindow BeginPaint EndPaint InvalidateRect GetClientRect AdjustWindowRect MessageBoxA FillRect LoadCursorA DestroyWindow CreateWindowExA RegisterClassA PostQuitMessage PeekMessageA DispatchMessageA TranslateMessage wsprintfA ShowWindow DefWindowProcA SendMessageA'.split()),
 'GDI32.DLL':set('GetDIBits CreateCompatibleDC CreateCompatibleBitmap DeleteDC BitBlt TextOutA CreateFontA DeleteObject GetStockObject SelectObject SetBkMode StretchDIBits SetStretchBltMode SetTextColor'.split()),
 'WINMM.DLL':set('waveOutOpen waveOutClose waveOutPrepareHeader waveOutUnprepareHeader waveOutWrite waveOutReset timeGetTime timeBeginPeriod timeEndPeriod'.split()),
}

def verify(path):
    data=path.read_bytes();u16=lambda n:struct.unpack_from('<H',data,n)[0];u32=lambda n:struct.unpack_from('<I',data,n)[0]
    pe=u32(0x3c);assert data[pe:pe+4]==b'PE\0\0','Missing PE signature'
    assert u16(pe+4)==0x14c,'Build must be x86'
    optional=pe+24;assert u16(optional)==0x10b,'Build must be PE32'
    os_version=(u16(optional+40),u16(optional+42));subsystem_version=(u16(optional+48),u16(optional+50))
    assert os_version<=(5,1) and subsystem_version<=(5,1),'PE version exceeds Windows XP'
    assert u16(optional+68)==2,'Expected a Windows GUI executable'
    sections=optional+u16(pe+20)
    def offset(rva):
        for n in range(u16(pe+6)):
            entry=sections+n*40;start=u32(entry+12);size=max(u32(entry+8),u32(entry+16))
            if start<=rva<start+size:return u32(entry+20)+rva-start
        raise ValueError(f'RVA outside sections: {rva:x}')
    def string(rva):
        start=offset(rva);return data[start:data.index(0,start)].decode('ascii')
    imports={};descriptor=offset(u32(optional+104))
    while u32(descriptor+12):
        library=string(u32(descriptor+12)).upper();assert library in APIS,f'Unexpected dependency: {library}'
        cursor=offset(u32(descriptor) or u32(descriptor+16));names=[]
        while u32(cursor):
            symbol=u32(cursor);assert not symbol&0x80000000,'Ordinal import needs an explicit compatibility review'
            name=string(symbol+2);assert name in APIS[library],f'Unexpected API: {library}!{name}'
            names.append(name);cursor+=4
        imports[library]=sorted(names);descriptor+=20
    assert set(imports)==set(APIS),'Missing required host system libraries'
    return dict(executable=str(path),bytes=len(data),format='PE32 x86 Windows GUI',os_version=os_version,subsystem_version=subsystem_version,imports=imports,build_host=platform.platform(),legacy_windows_runtime_verified=False)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('exe',type=Path);p.add_argument('--report',type=Path);a=p.parse_args();report=verify(a.exe)
    if a.report:a.report.write_text(json.dumps(report,indent=2)+'\n')
    print('PASS: PE32 x86, Windows 5.01 target, system DLLs only, approved legacy API imports.')
