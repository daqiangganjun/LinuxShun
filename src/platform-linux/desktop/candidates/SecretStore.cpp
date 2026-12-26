#include "../common/SecretService.h"
#include "../none/Stubs.h"

namespace ws::desktop {
std::vector<Candidate<SecretStore>> SecretStore::candidates()
{
    return {{"secret-service", [] { return makeSecretService(); }}};
}
std::unique_ptr<SecretStore> SecretStore::none(Support why) { return std::make_unique<none::SecretStore>(std::move(why)); }
}
