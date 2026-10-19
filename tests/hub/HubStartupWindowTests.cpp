#include "../../src/hub/HubStartupWindow.h"
#include "../../src/hub/HubStartupPlacement.h"
#include <stdexcept>
#include <iostream>
void check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(){
    using namespace nexus::hub;
    for(float dpi:{1.f,1.25f,1.5f,2.f})for(bool failed:{false,true}){
        const auto p=startup_placement(-1920,40,1920,1000,dpi,failed);
        check(std::abs((p.x+ p.width/2)-(-960))<=1,"Screen horizontal center");
        check(std::abs((p.y+ p.height/2)-540)<=1,"Work area vertical center");
        check(p.width<=1888 && p.height<=968,"Fits work area at high DPI");
        check(p.x>=-1920 && p.y>=40,"Negative monitor origin handled");
    }
#ifdef _WIN32
    int w=0,h=0;std::vector<unsigned char> pixels;
    check(load_hub_brand(std::filesystem::path(NEXUS_TEST_SOURCE_ROOT)/"assets/hub/icons/hub-brand.png",w,h,pixels),"Packaged brand source decodes");
    check(w>0 && h>0 && pixels.size()==size_t(w)*h*4,"Brand RGBA dimensions");
    check(!load_hub_brand(std::filesystem::path(NEXUS_TEST_SOURCE_ROOT)/"missing-logo.png",w,h,pixels),"Missing logo safe fallback");
#endif
    std::cout<<"Startup placement and brand tests passed\n";
}
