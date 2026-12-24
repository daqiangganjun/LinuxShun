    // 复用 nested_input 的显示端与合成器校验。仅用于虚拟会话。
    if (mode=="integration-route") {
        QFile log(qEnvironmentVariable("WORK")+u"/keys.log"_s);
        if (!log.open(QIODevice::WriteOnly|QIODevice::Append)) return 7;
        char command;
        while (::read(STDIN_FILENO,&command,1)==1) {
            if (command=='l') {
                org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTCTRL,1);
                key(KEY_L,4);
                org_kde_kwin_fake_input_keyboard_key(device,KEY_LEFTCTRL,0);
            } else if (command=='r') key(KEY_ENTER,4);
            else return 5;
            if (wl_display_roundtrip(display)<0) return 8;
            log.write(command=='l' ? "29+38\n" : "28\n");
            log.flush();
        }
    } else if (mode.startsWith("integration:")) {
        for (const auto& step : QByteArray(argv[1]).mid(12).split(' ')) {
            if (step=="press" || step=="release") {
                org_kde_kwin_fake_input_button(device,BTN_LEFT,step=="press");
                pause(65);
                continue;
            }
            if (step.contains(',')) {
                const auto at = step.split(',');
                if (at.size()!=2) return 5;
                org_kde_kwin_fake_input_pointer_motion_absolute(device,wl_fixed_from_int(at[0].toInt()),wl_fixed_from_int(at[1].toInt()));
                pause(36);
                continue;
            }
            const auto codes = step.split('+');
            const auto send = [&](unsigned code, bool down) {
                if (code==BTN_LEFT || code==BTN_RIGHT) org_kde_kwin_fake_input_button(device,code,down);
                else org_kde_kwin_fake_input_keyboard_key(device,code,down);
                pause(5);
            };
            for (const auto& code : codes) send(code.toUInt(),true);
            for (auto it=codes.crbegin(); it!=codes.crend(); ++it) send(it->toUInt(),false);
            pause(118);
        }
    } else
