#include "../../src/hub/HubLocalization.h"

#include <cassert>

int main() {
    using namespace nexus::hub;
    static_assert(HubLocalizationCatalog::text_count() > 0);
    assert(HubLocalizationCatalog::complete(HubLanguage::ZhCN));
    assert(HubLocalizationCatalog::complete(HubLanguage::EnUS));
    for (size_t index = 0; index < HubLocalizationCatalog::text_count(); ++index) {
        const auto id = static_cast<HubTextId>(index);
        assert(!HubLocalizationCatalog::text(HubLanguage::ZhCN, id).empty());
        assert(!HubLocalizationCatalog::text(HubLanguage::EnUS, id).empty());
    }
}
