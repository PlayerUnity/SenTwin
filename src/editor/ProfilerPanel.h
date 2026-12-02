#pragma once
#include "ProfilerSession.h"
namespace sentwin::editor {
class ProfilerPanel {
public:
    ProfilerSession session;
    void draw();
private:
    void plot();
    void overview();
    void stages();
    void tasks();
    void budgets();
    int view_filter_=0;
    uint64_t task_id_=0;
};
}
