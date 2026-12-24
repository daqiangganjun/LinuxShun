    if (m_codePage == CP_UTF8) {
        out += utf8(text);
        return 0;
    }
    const auto str = QString::fromWCharArray(text.data(),text.size());
    if (m_codePage == kUtf16CodePage) {
        for (const auto c : str) {
            out.push_back(char(c.unicode() & 255));
            out.push_back(char(c.unicode() >> 8));
        }
        return 0;
    }
    auto name = m_codePage == kGb18030CodePage ? "GB18030" : "CP"+std::to_string(m_codePage);
    auto converter = iconv_open(name.c_str(),"UTF-8");
    const auto close = qScopeGuard([&]{ if (converter != iconv_t(-1)) iconv_close(converter); });
    size_t lost = 0;
    for (const char32_t c : str.toUcs4()) {
        auto unit = QString::fromUcs4(&c,1);
        auto bytes = unit.toUtf8();
        char buffer[32], *in=bytes.data(), *dest=buffer;
        size_t n=bytes.size(),available=sizeof(buffer);
        if (converter != iconv_t(-1) && iconv(converter,&in,&n,&dest,&available) != size_t(-1))
            out.append(buffer,dest-buffer);
        else if (m_jsonEscapes) {
            for (QChar q : unit) appendJsonEscape(out,q.unicode());
        } else { ++lost; out+='?'; }
    }
    return lost;
