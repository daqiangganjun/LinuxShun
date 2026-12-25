#include "Dav.h"
#include "Smb.h"

namespace ws::net {
void install()
{
    setTransport(Kind::Dav, makeDav());
    setTransport(Kind::Smb, makeSmb());
}
}
