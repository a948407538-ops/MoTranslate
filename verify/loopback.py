"""Optional developer test only. Builds a separate loopback-only client with a fake key and a synthetic image."""
from http.server import BaseHTTPRequestHandler,HTTPServer
from pathlib import Path
import json,subprocess,threading,tempfile,time
root=Path(__file__).resolve().parent.parent
class Mock(BaseHTTPRequestHandler):
    def do_POST(self):
        assert self.path=='/chat/completions' and self.headers['Authorization']=='Bearer synthetic-key'
        payload=json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        assert payload['stream'] and payload['model']=='deepseek-flash'
        assert payload['messages'][1]['content'][1]['image_url']['url'].startswith('data:image/png;base64,')
        self.send_response(200);self.send_header('Content-Type','text/event-stream');self.end_headers()
        for piece in ('100,50,230,150,B|第一段\n','300,500,700,630,B|第二段\n'):
            line=json.dumps({'choices':[{'delta':{'content':piece}}]},ensure_ascii=False)
            self.wfile.write(('data: '+line+'\n\n').encode());self.wfile.flush();time.sleep(.17)
        self.wfile.write(b'data: [DONE]\n\n')
with HTTPServer(('127.0.0.1',0),Mock) as server, tempfile.TemporaryDirectory() as tmp:
    api=(root/'src/api.cpp').read_text(encoding='utf8').replace('api.deepseek.com','127.0.0.1').replace('WINHTTP_FLAG_SECURE','0').replace('INTERNET_DEFAULT_HTTPS_PORT',str(server.server_port)).replace('WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY','WINHTTP_ACCESS_TYPE_NO_PROXY')
    assert 'api.deepseek.com' not in api
    api+='''
int main(){CoInitializeEx(nullptr,COINIT_MULTITHREADED);try{
    int count=0;Entries items;translate(Image(400,120,0xff889977),protect("synthetic-key"),std::make_shared<std::atomic_bool>(false),[&](const Entries& e){items=e;++count;});
    CoUninitialize();return items.size()==2 && count==2 ? 0:2;
}catch(const std::exception& e){fprintf(stderr,"%s",e.what());return 1;}}
'''
    path=Path(tmp);(path/'mock.cpp').write_text(api,encoding='utf8')
    subprocess.run(['clang++','-std=c++20','-D_WIN32_WINNT=0x0A00','-static','-Isrc',path/'mock.cpp','obj/storage.o','-lwinhttp','-lwindowscodecs','-lcrypt32','-lole32','-luuid','-o',path/'mock.exe'],cwd=root,check=True)
    threading.Thread(target=server.handle_request,daemon=True).start()
    subprocess.run([path/'mock.exe'],timeout=12,check=True);print('WinHTTP loopback + two incremental callbacks PASS')
