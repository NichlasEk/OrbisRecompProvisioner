#include "recipe.h"
#include "mdns.h"
#include "cracktro_ui.h"
#include "fs_utils.h"
#include "http_server.h"
#include "pad_input.h"
#include "sha256.h"
#include "tracker_audio.h"
#include <cstdio>
#include <ctime>
#include <iterator>
#include <memory>
#include <unistd.h>

using namespace orbis_provisioner;
int main(int argc,char** argv) {
    std::string assets="/app0", root="/data/recomp/EutherPort/WRMS02332";
    std::string output="/data/pkg/EutherPort-Worms-SLES02332.pkg";
    GameManifest manifest{};
    manifest.http_port=80;
#ifndef __ORBIS__
    if(argc!=5) {fprintf(stderr,"worms_installer ASSETS DATA_ROOT OUTPUT_PKG PORT\n");return 2;}
    assets=argv[1];root=argv[2];output=argv[3];manifest.http_port=std::stoi(argv[4]);
#endif
    manifest.title="Worms Installer";
    manifest.presenter="Apothic TECH presents";
    manifest.title_id="WRMS02332";
    manifest.required_files={{"disc.bin",worms::disc_size,worms::disc_hash}};
    manifest.single_file_upload=true;
    manifest.ingest_flags=IngestFlags::kRawPlacement;
    manifest.data_root=root;
    if (FILE* page=fopen((assets+"/site.html").c_str(),"rb")) {
        char buf[4096]; size_t count;
        while((count=fread(buf,1,sizeof(buf),page))) manifest.installer_html.append(buf,count);
        fclose(page);
    }
    if(manifest.installer_html.empty())return 1;
    std::unique_ptr<FILE,decltype(&fclose)> instructions(fopen((assets+"/worms.recipe").c_str(),"rb"),fclose);
    worms::Recipe recipe;
    if(!recipe.read(instructions.get()))return 1;
    SharedProvisionerState state;
    auto status=[&](ProvisionerPhase phase,const char* message,double progress) {
        std::lock_guard<std::mutex> lock(state.mu);
        state.phase=phase;state.status_message=message;state.progress=progress;state.current_file.clear();
        state.error_message.clear();state.speed_mbps=0;
    };
    auto complete=[&]() {
        status(ProvisionerPhase::kComplete,"Game package ready in /data/pkg",1);
        state.provisioning_done=true;
    };
    auto build=[&]() {
        status(ProvisionerPhase::kVerifying,"Checking SLES-02332 disc",0);
        auto report=Provisioner_VerifyGameData(manifest);
        bool valid=report.all_ok;
        {std::lock_guard<std::mutex> lock(state.mu);state.verification=std::move(report);}
        if(!valid) {
            std::lock_guard<std::mutex> lock(state.mu);state.phase=ProvisionerPhase::kError;
            state.error_message="Disc checksum mismatch. Drop the supported BIN.";return;
        }
        status(ProvisionerPhase::kBuildingFpkg,"Building game package from disc",0);
        std::unique_ptr<FILE,decltype(&fclose)> disc(fopen((root+"/disc.bin").c_str(),"rb"),fclose);
        rewind(instructions.get());
        if(!disc || !recipe.read(instructions.get()) || !recipe.assemble(instructions.get(),disc.get(),output,[&](double p){
            std::lock_guard<std::mutex> lock(state.mu);state.progress=p;
        })) {
            std::lock_guard<std::mutex> lock(state.mu);state.phase=ProvisionerPhase::kError;
            state.error_message="Package build failed. Check free space and retry.";return;
        }
        disc.reset();remove((root+"/disc.bin").c_str());complete();
    };
    CracktroUi ui;
    TrackerAudio audio;
    PadInput pad;
    LocalName mdns;
    LanHttpServer server(manifest,root,state,build);
    if(recipe.matches(output)) {
        complete();
#ifndef __ORBIS__
        puts("Existing game package verified");return 0;
#endif
    } else {
        if(!EnsureDirectoryExists(root) || !EnsureParentDirectory(output))return 1;
        state.verification.required_count=1;
        state.verification.files.push_back(FileVerifyStatus{"disc.bin"});
        state.local_ip=DetectLocalIpv4Address();
        if(!server.Start()){
            manifest.http_port=8080;
            if(!server.Start())return 1;
        }
        auto port=server.BoundPort();
        auto suffix=port==80 ? std::string{} : ":"+std::to_string(port);
        state.url="http://"+(mdns.start(state.local_ip)?std::string("eutherport.local"):state.local_ip)+suffix;
        manifest.display_hint="Go to "+state.url+" and follow instructions   *   LAN: http://"+state.local_ip+suffix+"   *   ";
        printf("EutherPort listening on %s (%s)\n",state.url.c_str(),state.local_ip.c_str());fflush(stdout);
    }
    if(!ui.Init(state.url))return 1;
    ui.LoadArtwork(assets+"/worms.bgra");
    pad.Init();
    if(!state.provisioning_done)audio.Start(nullptr,0,{});
    for(;;) {
        mdns.poll();
        auto actions=pad.Poll();
        if(actions.toggle_mute) {bool mute=!state.audio_muted.load();state.audio_muted=mute;audio.SetMuted(mute);}
        ui.RenderFrame(manifest,state);
        if(state.provisioning_done) {
            server.Stop();audio.Stop();
#ifndef __ORBIS__
            return 0;
#endif
        }
        timespec delay{0,16000000}; nanosleep(&delay,nullptr);
    }
}
