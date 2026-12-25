# 截图进程里翻译服务提示的译文，附加到上游的译文文件。
foreach(row IN ITEMS
    "无法读取翻译插件清单。|Cannot read the translation plugin manifest.|Не удалось прочитать описание плагина перевода."
    "没有可用的翻译密钥。请在翻译设置中填写，或下载本地模型。以前保存过的话，请在“设置 → 插件”解锁系统密码保管服务|No translation key is available. Enter one in translation settings or download a local model. If you saved one before, unlock the system password service on the Plugins page in Settings|Ключ перевода недоступен. Введите его в настройках перевода или скачайте локальную модель. Если ключ уже сохранён, разблокируйте службу паролей системы в разделе «Настройки → Плагины»"
    "本地模型只允许使用回环地址|Local models can only use a loopback address|Локальные модели доступны только по адресу обратной петли"
    "请检查翻译服务地址。|Check the translation service address.|Проверьте адрес службы перевода."
    "请检查翻译服务设置和网络连接（HTTP %1）。|Check the translation settings and your connection (HTTP %1).|Проверьте настройки перевода и подключение (HTTP %1).")
    string(REPLACE "|" ";" parts "${row}")
    list(GET parts 0 zh)
    list(GET parts 1 en)
    list(GET parts 2 ru)
    foreach(lang IN ITEMS en ru)
        string(APPEND capture_messages_${lang} "<message><source>${zh}</source><translation>${${lang}}</translation></message>\n")
    endforeach()
endforeach()
