    struct Stroke { unsigned code; bool shift; };
    uint32_t group=0,lockedMods=0;
    QVector<Stroke> strokes(const QString& text)
    {
        QVector<Stroke> out;
        if (!device || locked) return out;
        auto* map=ei_device_keyboard_get_keymap(device);
        auto* context=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        if (!context) return {};
        xkb_keymap* layout=nullptr;
        if (map && ei_keymap_get_type(map)==EI_KEYMAP_TYPE_XKB && ei_keymap_get_size(map)<(4u<<20)) {
            QByteArray keys(int(ei_keymap_get_size(map)),0);
            if (::pread(ei_keymap_get_fd(map),keys.data(),keys.size(),0)==keys.size())
                layout=xkb_keymap_new_from_string(context,keys.constData(),XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
        } else if (!map && qEnvironmentVariableIsSet("WINSHUN_NESTED")) {
            xkb_rule_names rules{};
            rules.layout="us";
            layout=xkb_keymap_new_from_names(context,&rules,XKB_KEYMAP_COMPILE_NO_FLAGS);
        }
        xkb_context_unref(context);
        if (!layout) return {};
        QHash<uint,Stroke> codes;
        auto* state=xkb_state_new(layout);
        if (state) {
            const auto shift=xkb_keymap_mod_get_index(layout,XKB_MOD_NAME_SHIFT);
            for (int level=0;level<2 && shift<32;++level) {
                xkb_state_update_mask(state,unsigned(level)<<shift,0,lockedMods,0,0,group);
                for (auto key=xkb_keymap_min_keycode(layout);key<=xkb_keymap_max_keycode(layout) && key<256;++key) {
                    if (key<8 || (key>=KEY_KP7+8 && key<=KEY_KPDOT+8)) continue;
                    auto point=xkb_state_key_get_utf32(state,key);
                    if (point && !codes.contains(point)) codes.insert(point,{key-8,bool(level)});
                }
            }
            xkb_state_unref(state);
        }
        xkb_keymap_unref(layout);
        codes.insert('\n',{KEY_ENTER,false});
        codes.insert('\t',{KEY_TAB,false});
        for (auto point : QString(text).replace(u"\r\n"_s,u"\n"_s).toUcs4()) {
            if (!codes.contains(point) || (point<32 && point!='\t' && point!='\n')) return {};
            out.push_back(codes.value(point));
        }
        return out;
    }
    bool stroke(Stroke s)
    {
        if (!device || locked) return false;
        auto key=[this](unsigned code,bool down){
            ei_device_keyboard_key(device,code,down);
            ei_device_frame(device,ei_now(sender));
        };
        ei_device_start_emulating(device,++sequence);
        if (s.shift) key(KEY_LEFTSHIFT,true);
        key(s.code,true);
        key(s.code,false);
        if (s.shift) key(KEY_LEFTSHIFT,false);
        ei_device_stop_emulating(device);
        dispatch();
        return device && !locked;
    }
