package dev.opentunnel.vpn.util

import dev.opentunnel.vpn.data.AppLanguage

/**
 * Product text for Chinese, English and Persian, including system-language selection.
 */
object Strings {

    /** Wraps a LTR technical term with Unicode LTR marks (\u200E) to prevent line flips in RTL text. */
    fun ltr(text: String): String = "\u200E$text\u200E"

    private fun effective(language: AppLanguage): AppLanguage = if (language != AppLanguage.SYSTEM) language else when (java.util.Locale.getDefault().language) {
        "zh" -> AppLanguage.CHINESE
        "fa" -> AppLanguage.PERSIAN
        else -> AppLanguage.ENGLISH
    }
    fun isRtl(language: AppLanguage): Boolean = effective(language) == AppLanguage.PERSIAN
    fun isChinese(language: AppLanguage): Boolean = effective(language) == AppLanguage.CHINESE
    fun text(language: AppLanguage, chinese: String, english: String): String = if (isChinese(language)) chinese else english

    // ── Screen Titles & Navigation ──────────────────────────────────────────
    fun profileManagementTitle(lang: AppLanguage): String = if (isChinese(lang)) "连接配置" else if (isRtl(lang)) "مدیریت پروفایل‌ها" else "Profile Management"
    fun back(lang: AppLanguage) = if (isChinese(lang)) "返回" else if (isRtl(lang)) "بازگشت" else "Back"
    fun importProfile(lang: AppLanguage) = if (isChinese(lang)) "导入 .vpn" else if (isRtl(lang)) "وارد کردن ‎.vpn" else "Import .vpn"
    fun exportSelected(lang: AppLanguage) = if (isChinese(lang)) "导出所选" else if (isRtl(lang)) "صدور پروفایل انتخاب‌شده" else "Export selected"
    fun moveUp(lang: AppLanguage) = if (isChinese(lang)) "上移" else if (isRtl(lang)) "انتقال به بالا" else "Move up"
    fun publicProfileHint(lang: AppLanguage) = if (isChinese(lang)) "公共配置不包含账号、密码或令牌。" else if (isRtl(lang)) "پروفایل عمومی شامل نام کاربری، رمز عبور یا توکن نیست." else "Public profiles contain no username, password or token."
    fun profileOperationFailed(lang: AppLanguage) = if (isChinese(lang)) "操作失败，请检查文件格式、存储和权限。" else if (isRtl(lang)) "عملیات انجام نشد. قالب فایل، فضای ذخیره‌سازی و مجوزها را بررسی کنید." else "Operation failed. Check the file format, storage and permissions."
    fun editProfileTitle(lang: AppLanguage, name: String): String = if (isChinese(lang)) (if (name.isBlank()) "新建配置" else "编辑“$name”") else
        if (isRtl(lang)) {
            if (name.isNotBlank()) "ویرایش «$name»" else "پروفایل جدید"
        } else {
            if (name.isNotBlank()) "Editing \"$name\"" else "New profile"
        }
    fun splitTunnelTitle(lang: AppLanguage): String = if (isChinese(lang)) "应用分流" else if (isRtl(lang)) "اسپلیت تانلینگ برنامه" else "App Split Tunneling"
    fun logsTitle(lang: AppLanguage): String = if (isChinese(lang)) "连接日志" else if (isRtl(lang)) "لاگ‌های اتصال" else "Connection log"
    fun settingsTitle(lang: AppLanguage): String = if (isChinese(lang)) "设置" else if (isRtl(lang)) "تنظیمات" else "Settings"

    // ── HomeScreen ───────────────────────────────────────────────────────────
    fun notConnected(lang: AppLanguage): String = if (isChinese(lang)) "未连接" else if (isRtl(lang)) "متصل نیست" else "Not connected"
    fun connecting(lang: AppLanguage): String = if (isChinese(lang)) "正在连接…" else if (isRtl(lang)) "در حال اتصال…" else "Connecting…"
    fun authenticating(lang: AppLanguage): String = if (isChinese(lang)) "正在验证身份…" else if (isRtl(lang)) "در حال احراز هویت…" else "Authenticating…"
    fun preparing(lang: AppLanguage): String = if (isChinese(lang)) "正在准备…" else if (isRtl(lang)) "در حال آماده‌سازی…" else "Preparing…"
    fun disconnecting(lang: AppLanguage): String = if (isChinese(lang)) "正在断开…" else if (isRtl(lang)) "در حال قطع اتصال…" else "Disconnecting…"
    fun reconnecting(lang: AppLanguage): String = if (isChinese(lang)) "正在重连…" else if (isRtl(lang)) "در حال اتصال مجدد…" else "Reconnecting…"
    fun connected(lang: AppLanguage): String = if (isChinese(lang)) "安全隧道已建立" else if (isRtl(lang)) "اتصال امن برقرار است" else "Secure tunnel active"
    fun connectionFailed(lang: AppLanguage): String = if (isChinese(lang)) "连接失败" else if (isRtl(lang)) "خطا در اتصال" else "Connection failed"
    fun downloaded(lang: AppLanguage): String = if (isChinese(lang)) "已下载" else if (isRtl(lang)) "دریافتی (دانلود)" else "Downloaded"
    fun uploaded(lang: AppLanguage): String = if (isChinese(lang)) "已上传" else if (isRtl(lang)) "ارسالی (آپلود)" else "Uploaded"
    fun connectionDetails(lang: AppLanguage): String = if (isChinese(lang)) "连接信息" else if (isRtl(lang)) "جزئیات اتصال" else "Connection"
    fun ipv4Address(lang: AppLanguage): String = if (isChinese(lang)) "IPv4 地址" else if (isRtl(lang)) "آدرس ${ltr("IPv4")}" else "IPv4 address"
    fun ipv6Address(lang: AppLanguage): String = if (isChinese(lang)) "IPv6 地址" else if (isRtl(lang)) "آدرس ${ltr("IPv6")}" else "IPv6 address"
    fun dnsServers(lang: AppLanguage): String = if (isChinese(lang)) "DNS 服务器" else if (isRtl(lang)) "سرورهای ${ltr("DNS")}" else "DNS"
    fun searchDomain(lang: AppLanguage): String = if (isChinese(lang)) "搜索域" else if (isRtl(lang)) "دامنه جستجو" else "Search domain"
    fun mtuLabel(lang: AppLanguage): String = if (isChinese(lang)) "MTU" else if (isRtl(lang)) "مقدار ${ltr("MTU")}" else "MTU"
    fun tlsChannel(lang: AppLanguage): String = if (isChinese(lang)) "TLS 通道" else if (isRtl(lang)) "کانال ${ltr("TLS")}" else "TLS channel"
    fun dtlsChannel(lang: AppLanguage): String = if (isChinese(lang)) "DTLS 通道" else if (isRtl(lang)) "کانال ${ltr("DTLS")}" else "DTLS channel"
    // ── Connect Orb Labels ──────────────────────────────────────────────────
    fun orbConnect(lang: AppLanguage): String = if (isChinese(lang)) "连接" else if (isRtl(lang)) "اتصال" else "CONNECT"
    fun orbConnected(lang: AppLanguage): String = if (isChinese(lang)) "已连接" else if (isRtl(lang)) "متصل" else "CONNECTED"
    fun orbRetry(lang: AppLanguage): String = if (isChinese(lang)) "重试" else if (isRtl(lang)) "تلاش مجدد" else "RETRY"
    fun orbStopping(lang: AppLanguage): String = if (isChinese(lang)) "正在断开" else if (isRtl(lang)) "توقف" else "STOPPING"
    fun orbCancel(lang: AppLanguage): String = if (isChinese(lang)) "取消" else if (isRtl(lang)) "لغو" else "CANCEL"

    // ── Profile Management ──────────────────────────────────────────────────
    fun addProfile(lang: AppLanguage): String = if (isChinese(lang)) "添加配置" else if (isRtl(lang)) "افزودن پروفایل" else "Add profile"
    fun noProfilesYet(lang: AppLanguage): String = if (isChinese(lang)) "尚无连接配置" else if (isRtl(lang)) "هیچ پروفایلی ثبت نشده است" else "No profiles yet"
    fun deleteProfileConfirm(lang: AppLanguage, name: String): String = if (isChinese(lang)) "删除配置“$name”？" else
        if (isRtl(lang)) "آیا از حذف پروفایل «$name» اطمینان دارید؟" else "Are you sure you want to delete profile \"$name\"?"
    fun delete(lang: AppLanguage): String = if (isChinese(lang)) "删除" else if (isRtl(lang)) "حذف" else "Delete"
    fun cancel(lang: AppLanguage): String = if (isChinese(lang)) "取消" else if (isRtl(lang)) "لغو" else "Cancel"
    fun save(lang: AppLanguage): String = if (isChinese(lang)) "保存" else if (isRtl(lang)) "ذخیره" else "Save"

    // ── ProfileScreen Fields ─────────────────────────────────────────────────
    fun profileName(lang: AppLanguage): String = if (isChinese(lang)) "配置名称" else if (isRtl(lang)) "نام پروفایل" else "Profile name"
    fun serverAddress(lang: AppLanguage): String = if (isChinese(lang)) "服务器地址" else if (isRtl(lang)) "آدرس سرور (گیت‌وی)" else "Server address"
    fun serverCredentials(lang: AppLanguage): String = if (isChinese(lang)) "更换主机或端口会清除旧凭据；本次重新填写的内容会保留。" else
        if (isRtl(lang)) "با تغییر سرور، اطلاعات ورود قبلی حذف می‌شود؛ مقادیر تازه واردشده حفظ می‌شوند." else
        "Changing the host or port clears inherited credentials; values entered in this edit are kept."
    fun caCertificate(lang: AppLanguage): String = if (isChinese(lang)) "CA 证书" else if (isRtl(lang)) "گواهی امنیتی ${ltr("CA")}" else "CA certificate"
    fun userCertificate(lang: AppLanguage): String = if (isChinese(lang)) "用户证书" else if (isRtl(lang)) "گواهی کاربر" else "User certificate"
    fun privateKey(lang: AppLanguage): String = if (isChinese(lang)) "私钥" else if (isRtl(lang)) "کلید خصوصی (${ltr("Private key")})" else "Private key"
    fun softwareToken(lang: AppLanguage): String = if (isChinese(lang)) "软件令牌" else if (isRtl(lang)) "توکن نرم‌افزاری" else "Software token"
    fun tokenString(lang: AppLanguage): String = if (isChinese(lang)) "令牌内容" else if (isRtl(lang)) "رشته توکن (${ltr("Token string")})" else "Token string"
    fun username(lang: AppLanguage): String = if (isChinese(lang)) "用户名" else if (isRtl(lang)) "نام کاربری" else "Username"
    fun password(lang: AppLanguage): String = if (isChinese(lang)) "密码" else if (isRtl(lang)) "رمز عبور" else "Password"
    fun authGroup(lang: AppLanguage): String = if (isChinese(lang)) "认证分组（可选）" else if (isRtl(lang)) "گروه احراز هویت (اختیاری)" else "Auth group (optional)"
    fun advancedOptions(lang: AppLanguage): String = if (isChinese(lang)) "高级设置" else if (isRtl(lang)) "تنظیمات پیشرفته" else "Advanced options"
    fun hideAdvancedOptions(lang: AppLanguage): String = if (isChinese(lang)) "收起高级设置" else if (isRtl(lang)) "پنهان‌سازی تنظیمات پیشرفته" else "Hide advanced options"
    fun reportedOs(lang: AppLanguage): String = if (isChinese(lang)) "向服务器报告的系统" else if (isRtl(lang)) "سیستم‌عامل گزارش‌شده (${ltr("Reported OS")})" else "Reported OS"
    fun splitTunnelMode(lang: AppLanguage): String = if (isChinese(lang)) "分流方式" else if (isRtl(lang)) "حالت تونل‌سازی جداگانه" else "Split tunnel mode"
    fun splitTunnelNetworks(lang: AppLanguage): String = if (isChinese(lang)) "网段分流" else if (isRtl(lang)) "شبکه‌های تونل‌سازی جداگانه" else "Split tunnel networks"
    fun disableXmlPost(lang: AppLanguage): String = if (isChinese(lang)) "禁用 XML POST" else if (isRtl(lang)) "غیرفعال‌سازی ${ltr("XML POST")}" else "Disable XML POST"
    fun disableXmlPostSub(lang: AppLanguage): String = if (isChinese(lang)) "使用网关的备用认证流程" else
        if (isRtl(lang)) "استفاده از پروتکل قدیمی احراز هویت" else "Use the old authentication handshake; may fail on newer servers"
    fun requirePfs(lang: AppLanguage): String = if (isChinese(lang)) "要求前向保密" else if (isRtl(lang)) "الزامی بودن ${ltr("PFS")}" else "Require PFS"
    fun requirePfsSub(lang: AppLanguage): String = if (isChinese(lang)) "仅使用支持前向保密的加密套件" else
        if (isRtl(lang)) "استفاده انحصاری از الگوریتم‌های ${ltr("Perfect Forward Secrecy")}" else "Only negotiate cipher suites with Perfect Forward Secrecy"
    fun overrideDpdTimeout(lang: AppLanguage): String = if (isChinese(lang)) "自定义断线检测间隔" else if (isRtl(lang)) "تغییر مهلت ${ltr("DPD")}" else "Override DPD timeout"
    fun overrideDpdTimeoutSub(lang: AppLanguage): String = if (isChinese(lang)) "覆盖服务器的断线检测设置" else
        if (isRtl(lang)) "تعیین زمان اختصاصی تشخیص قطع ارتباط" else "Use a custom Dead Peer Detection timeout instead of the server default"
    fun dpdSeconds(lang: AppLanguage): String = if (isChinese(lang)) "检测间隔（秒）" else if (isRtl(lang)) "مهلت ${ltr("DPD")} (ثانیه)" else "DPD timeout (seconds)"
    fun vpnProtocol(lang: AppLanguage): String = if (isChinese(lang)) "VPN 协议" else if (isRtl(lang)) "پروتکل ${ltr("VPN")}" else "VPN protocol"

    // ── Split Tunneling ─────────────────────────────────────────────────────
    fun splitTunnelHeaderTitle(lang: AppLanguage): String = if (isChinese(lang)) "应用路由" else if (isRtl(lang)) "مسیریابی مستقیم برنامه‌ها" else "Route apps around the VPN"
    fun splitTunnelDisabledSub(lang: AppLanguage): String = if (isChinese(lang)) "所有应用按 VPN 网络路由设置连接" else if (isRtl(lang)) "در حال حاضر تمام برنامه‌ها از تونل عبور می‌کنند" else "Every app currently goes through the tunnel"
    fun splitTunnelNoAppsSub(lang: AppLanguage): String = if (isChinese(lang)) "请选择应用" else if (isRtl(lang)) "برنامه‌هایی که نباید از تونل عبور کنند را انتخاب کنید" else "Pick the apps to leave outside the tunnel"
    fun splitTunnelExcludeCountSub(lang: AppLanguage, count: Int): String = if (isChinese(lang)) "$count 个应用使用普通网络" else
        if (isRtl(lang)) "$count برنامه مستقیم به اینترنت متصل می‌شوند" else "$count app(s) will use your normal connection"
    fun splitTunnelIncludeCountSub(lang: AppLanguage, count: Int): String = if (isChinese(lang)) "仅 $count 个应用使用 VPN" else
        if (isRtl(lang)) "تنها $count برنامه از تونل استفاده خواهند کرد" else "Only $count app(s) will use the tunnel"
    fun splitTunnelNotice(lang: AppLanguage): String = if (isChinese(lang)) "更改在下次建立连接时生效。" else if (isRtl(lang)) "تغییرات در اتصال بعدی تونل اعمال می‌شوند." else "Changes apply the next time the tunnel connects."
    fun splitTunnelBypassMode(lang: AppLanguage): String = if (isChinese(lang)) "所选应用绕过 VPN" else if (isRtl(lang)) "عدم عبور برنامه‌های انتخاب‌شده" else "Selected apps bypass VPN"
    fun splitTunnelOnlyMode(lang: AppLanguage): String = if (isChinese(lang)) "仅所选应用使用 VPN" else if (isRtl(lang)) "فقط برنامه‌های انتخاب‌شده" else "Only selected use VPN"
    fun splitTunnelSearchPlaceholder(lang: AppLanguage): String = if (isChinese(lang)) "搜索应用" else if (isRtl(lang)) "جستجوی برنامه‌ها…" else "Search apps"
    fun splitTunnelClear(lang: AppLanguage): String = if (isChinese(lang)) "清空" else if (isRtl(lang)) "پاک‌سازی" else "Clear"
    fun splitTunnelFilterAll(lang: AppLanguage): String = if (isChinese(lang)) "全部" else if (isRtl(lang)) "همه" else "All"
    fun splitTunnelFilterSelected(lang: AppLanguage): String = if (isChinese(lang)) "已选择" else if (isRtl(lang)) "انتخاب‌شده" else "Selected"
    fun splitTunnelFilterInstalled(lang: AppLanguage): String = if (isChinese(lang)) "已安装" else if (isRtl(lang)) "نصب‌شده" else "Installed"
    fun splitTunnelFilterSystem(lang: AppLanguage): String = if (isChinese(lang)) "系统应用" else if (isRtl(lang)) "سیستم" else "System"
    fun splitTunnelEmptyDisabled(lang: AppLanguage): String = if (isChinese(lang)) "开启应用分流后选择需要绕过 VPN 的应用。" else
        if (isRtl(lang)) "برای تعیین برنامه‌های خارج از ${ltr("VPN")}، تونل‌سازی جداگانه را روشن کنید." else "Turn split tunnelling on to choose which apps skip the VPN."
    fun splitTunnelNoMatches(lang: AppLanguage, query: String): String = if (isChinese(lang)) "没有匹配“$query”的应用。" else
        if (isRtl(lang)) "هیچ برنامه‌ای با «$query» مطابقت نداشت." else "No apps match \"$query\"."

    // ── SettingsScreen ───────────────────────────────────────────────────────
    fun appearance(lang: AppLanguage): String = if (isChinese(lang)) "外观" else if (isRtl(lang)) "ظاهر و پوسته" else "Appearance"
    fun theme(lang: AppLanguage): String = if (isChinese(lang)) "主题" else if (isRtl(lang)) "پوسته برنامه" else "Theme"
    fun themeSystem(lang: AppLanguage): String = if (isChinese(lang)) "跟随系统" else if (isRtl(lang)) "سیستم" else "System"
    fun themeDark(lang: AppLanguage): String = if (isChinese(lang)) "深色" else if (isRtl(lang)) "تاریک" else "Dark"
    fun themeLight(lang: AppLanguage): String = if (isChinese(lang)) "浅色" else if (isRtl(lang)) "روشن" else "Light"
    fun appLanguageLabel(lang: AppLanguage): String = if (isChinese(lang)) "语言" else if (isRtl(lang)) "زبان برنامه" else "App Language"
    fun langSystem(lang: AppLanguage): String = if (isChinese(lang)) "跟随系统" else if (isRtl(lang)) "پیش‌فرض سیستم" else "System Default"
    fun dynamicColorTitle(lang: AppLanguage): String = if (isChinese(lang)) "动态配色" else if (isRtl(lang)) "رنگ‌بندی پوسته سیستم" else "Wallpaper colours"
    fun dynamicColorSub(lang: AppLanguage): String = if (isChinese(lang)) "使用系统壁纸配色" else
        if (isRtl(lang)) "هماهنگ‌سازی رنگ‌های برنامه با تصویر پس‌زمینه (${ltr("Material You")})" else "Tint the app with your Material You palette"
    fun tunnelBehaviour(lang: AppLanguage): String = if (isChinese(lang)) "连接设置" else if (isRtl(lang)) "رفتار تونل" else "Tunnel behaviour"
    fun bypassLocal(lang: AppLanguage): String = if (isChinese(lang)) "绕过本地网络" else if (isRtl(lang)) "عدم عبور ترافیک شبکه محلی از ${ltr("VPN")}" else "Keep local network off the VPN"
    fun bypassLocalSub(lang: AppLanguage): String = if (isChinese(lang)) "保留本地设备访问；服务器明确下发的网段仍走 VPN" else
        if (isRtl(lang)) "پرینترها و دستگاه‌های شبکه محلی متصل می‌مانند" else "Printers, NAS and casting keep working while connected"
    fun reconnectNetwork(lang: AppLanguage): String = if (isChinese(lang)) "网络变化后重连" else if (isRtl(lang)) "اتصال مجدد هنگام تغییر شبکه" else "Reconnect on network change"
    fun reconnectNetworkSub(lang: AppLanguage): String = if (isChinese(lang)) "在 Wi-Fi 与移动网络切换时恢复连接" else
        if (isRtl(lang)) "اتصال مجدد هنگام جابجایی بین ${ltr("Wi-Fi")} و دیتای موبایل" else "Re-establish the tunnel when moving between Wi-Fi and mobile data"
    fun connectOnBoot(lang: AppLanguage): String = if (isChinese(lang)) "设备启动后连接" else if (isRtl(lang)) "اتصال خودکار پس از روشن شدن دستگاه" else "Connect after restart"
    fun connectOnBootSub(lang: AppLanguage): String = if (isChinese(lang)) "需要已授予 VPN 权限，并保存完整连接配置" else
        if (isRtl(lang)) "نیازمند اعطای حداقل یک‌بار مجوز ${ltr("VPN")} است" else "Needs VPN permission to have been granted at least once"
    fun systemSection(lang: AppLanguage): String = if (isChinese(lang)) "系统" else if (isRtl(lang)) "سیستم" else "System"
    fun alwaysOnVpn(lang: AppLanguage): String = if (isChinese(lang)) "始终开启 VPN" else if (isRtl(lang)) "${ltr("VPN")} همیشه روشن" else "Always-on VPN"
    fun alwaysOnVpnSub(lang: AppLanguage): String = if (isChinese(lang)) "打开系统 VPN 设置，可开启始终连接和断线保护" else
        if (isRtl(lang)) "باز کردن تنظیمات ${ltr("VPN")} اندروید برای فعال‌سازی اتصال همیشگی" else "Open Android's VPN settings to make this the always-on VPN and block traffic when it drops"
    fun batteryOptimization(lang: AppLanguage): String = if (isChinese(lang)) "电池与后台运行" else
        if (isRtl(lang)) "بهینه‌سازی باتری و اجرای خودکار" else "Battery & background restrictions"
    fun batteryOptimizationSub(lang: AppLanguage): String = if (isChinese(lang)) "检查后台限制和电池优化设置" else
        if (isRtl(lang)) "مدیریت اجرای برنامه در پس‌زمینه برای جلوگیری از قطع شدن اتصال" else "Manage background running and battery settings to prevent connection drops"
    fun statsNotification(lang: AppLanguage): String = if (isChinese(lang)) "通知中显示流量" else if (isRtl(lang)) "نمایش میزان ترافیک در اعلان" else "Traffic counters in the notification"
    fun statsNotificationSub(lang: AppLanguage): String = if (isChinese(lang)) "显示当前连接的上传和下载总量" else
        if (isRtl(lang)) "نمایش مجموع ترافیک ارسالی و دریافتی در اعلان" else "Show total up/down in the ongoing notification"
    fun hapticFeedbackTitle(lang: AppLanguage): String = if (isChinese(lang)) "触感反馈" else if (isRtl(lang)) "بازخورد لمسی (ویبره)" else "Haptic feedback"
    fun hapticFeedbackSub(lang: AppLanguage): String = if (isChinese(lang)) "操作和连接状态变化时提供触感反馈" else
        if (isRtl(lang)) "ارائه ویبره هنگام اسکرول لیست‌ها، تغییر وضعیت اتصال و تاگل‌های اصلی" else "Vibrate on list scrolling, connection status change, and main toggles"
    fun diagnostics(lang: AppLanguage): String = if (isChinese(lang)) "诊断" else if (isRtl(lang)) "عیب‌یابی و لاگ" else "Diagnostics"
    fun verboseLogging(lang: AppLanguage): String = if (isChinese(lang)) "详细日志" else if (isRtl(lang)) "ثبت لاگ‌های تفصیلی (${ltr("Verbose")})" else "Verbose logging"
    fun storageRetry(lang: AppLanguage): String = if (isChinese(lang)) "无法读取配置，点击重新加载" else if (isRtl(lang)) "خواندن تنظیمات ممکن نیست؛ تلاش مجدد" else "Cannot read settings. Tap to reload."
    fun nextConnection(lang: AppLanguage): String = if (isChinese(lang)) "下次连接生效" else if (isRtl(lang)) "در اتصال بعدی اعمال می‌شود" else "Applies to the next connection"
    fun verboseLoggingSub(lang: AppLanguage): String = if (isChinese(lang)) "记录脱敏后的 OpenConnect 调试信息" else
        if (isRtl(lang)) "شامل کردن لاگ‌های دیباگ ${ltr("openconnect")} در لاگ اتصال" else "Include openconnect debug output in the connection log"
    fun about(lang: AppLanguage): String = if (isChinese(lang)) "关于" else if (isRtl(lang)) "درباره برنامه" else "About"

    // ── Additional UI & File Picker Strings ───────────────────────────────────
    fun selectProfileTitle(lang: AppLanguage): String = if (isChinese(lang)) "选择连接配置" else if (isRtl(lang)) "انتخاب پروفایل اتصال" else "Select VPN Profile"
    fun manageProfilesAction(lang: AppLanguage): String = if (isChinese(lang)) "管理配置…" else if (isRtl(lang)) "مدیریت پروفایل‌ها…" else "Manage profiles…"
    fun selectAllApps(lang: AppLanguage): String = if (isChinese(lang)) "全选" else if (isRtl(lang)) "انتخاب همه" else "Select all"
    fun logLevelAll(lang: AppLanguage): String = if (isChinese(lang)) "全部" else if (isRtl(lang)) "همه" else "All"
    fun logLevelError(lang: AppLanguage): String = if (isChinese(lang)) "错误" else if (isRtl(lang)) "خطاها" else "Errors"
    fun logLevelInfo(lang: AppLanguage): String = if (isChinese(lang)) "信息" else if (isRtl(lang)) "اطلاعات" else "Info"
    fun logLevelApp(lang: AppLanguage): String = if (isChinese(lang)) "应用" else if (isRtl(lang)) "برنامه" else "App"
    fun autoScrollLabel(lang: AppLanguage): String = if (isChinese(lang)) "自动滚动" else if (isRtl(lang)) "پیمایش خودکار" else "Auto-scroll"

    // ── HomeScreen — previously hardcoded strings ────────────────────────────
    /** Shown in the profile row when the profile has no server/username yet. */
    fun tapToSetupProfile(lang: AppLanguage): String = if (isChinese(lang)) "填写服务器、用户名和密码" else
        if (isRtl(lang)) "برای افزودن سرور، نام کاربری و رمز عبور لمس کنید" else "Tap to add your server, username and password"

    /** Shown in ConnectionDetails when DTLS is not active. */
    fun dtlsNotEstablished(lang: AppLanguage): String = if (isChinese(lang)) "未建立，当前使用 TLS" else
        if (isRtl(lang)) "برقرار نشده (فقط ${ltr("TLS")})" else "not established (TLS only)"

    /** Label for the gateway-pushed routes row in ConnectionDetails. */
    fun gatewayRoutes(lang: AppLanguage): String = if (isChinese(lang)) "服务器路由" else
        if (isRtl(lang)) "مسیرهای گیت‌وی" else "Gateway routes"

    /** Label for the apps-outside-tunnel count in ConnectionDetails. */
    fun appsOutsideTunnel(lang: AppLanguage): String = if (isChinese(lang)) "分流应用数量" else
        if (isRtl(lang)) "برنامه‌های خارج از تونل" else "Apps outside the tunnel"

    /** Summary shown on HomeScreen when app split-tunnel is disabled. */
    fun splitTunnelOffSummary(lang: AppLanguage): String = if (isChinese(lang)) "关闭：遵循服务器路由" else
        if (isRtl(lang)) "خاموش — تمام برنامه‌ها از ${ltr("VPN")} استفاده می‌کنند" else "Off — every app uses the VPN"

    /** Summary shown on HomeScreen when app split-tunnel is on but no apps selected. */
    fun splitTunnelNoAppsSelectedSummary(lang: AppLanguage): String = if (isChinese(lang)) "已开启，尚未选择应用" else
        if (isRtl(lang)) "روشن، اما هیچ برنامه‌ای انتخاب نشده" else "On, but no apps selected yet"

    /** Summary shown on HomeScreen when network split-tunnel is disabled. */
    fun splitTunnelNetworksOffSummary(lang: AppLanguage): String = if (isChinese(lang)) "关闭：遵循服务器路由" else
        if (isRtl(lang)) "خاموش — همه ترافیک از ${ltr("VPN")} عبور می‌کند" else "Off — all networks route through VPN"

    /** Summary shown on HomeScreen when network split-tunnel is on but no networks added. */
    fun splitTunnelNetworksNoEntriesSummary(lang: AppLanguage): String = if (isChinese(lang)) "已开启，尚未添加网段" else
        if (isRtl(lang)) "روشن، اما هیچ شبکه یا سایتی اضافه نشده" else "On, but no networks or sites added"

    // ── Service Notification Prompts ─────────────────────────────────────────
    /** Notification body when the gateway asks for extra credentials at runtime. */
    fun promptAuthNotification(lang: AppLanguage): String = if (isChinese(lang)) "服务器需要补充认证信息。" else
        if (isRtl(lang)) "درگاه ${ltr("VPN")} اطلاعات ورود بیشتری می‌خواهد." else "The VPN gateway is asking for more sign-in details."

    /** Notification body when the gateway certificate needs user review. */
    fun promptCertTrustNotification(lang: AppLanguage): String = if (isChinese(lang)) "请核对服务器证书后继续连接。" else
        if (isRtl(lang)) "گواهی درگاه باید قبل از اتصال بررسی شود." else "The gateway's certificate needs to be reviewed before connecting."

    // ── App Traffic Monitor ──────────────────────────────────────────────────
    fun trafficMonitorTitle(lang: AppLanguage): String = if (isChinese(lang)) "应用流量" else
        if (isRtl(lang)) "مصرف شبکه برنامه‌ها" else "App Traffic Monitor"

    fun trafficTotal(lang: AppLanguage): String = if (isChinese(lang)) "累计流量" else
        if (isRtl(lang)) "مجموع مصرف" else "Total Traffic"

    fun trafficActiveApps(lang: AppLanguage, count: Int): String = if (isChinese(lang)) "$count 个活跃统计组" else
        if (isRtl(lang)) "$count گروه فعال" else "$count active groups"

    fun trafficTotalApps(lang: AppLanguage, count: Int): String = if (isChinese(lang)) "$count 个统计组" else
        if (isRtl(lang)) "$count گروه پایش‌شده" else "$count monitored groups"

    fun trafficFilterAll(lang: AppLanguage): String = if (isChinese(lang)) "全部" else
        if (isRtl(lang)) "همه" else "All"

    fun trafficFilterActive(lang: AppLanguage): String = if (isChinese(lang)) "有流量" else
        if (isRtl(lang)) "فقط فعال" else "Active Only"

    fun trafficSortTotal(lang: AppLanguage): String = if (isChinese(lang)) "累计流量" else
        if (isRtl(lang)) "مجموع مصرف" else "Total Traffic"

    fun trafficSortDownload(lang: AppLanguage): String = if (isChinese(lang)) "下载量" else
        if (isRtl(lang)) "دانلود" else "Download"

    fun trafficSortUpload(lang: AppLanguage): String = if (isChinese(lang)) "上传量" else
        if (isRtl(lang)) "آپلود" else "Upload"

    fun trafficSortDownloadSpeed(lang: AppLanguage): String = if (isChinese(lang)) "下载速率" else
        if (isRtl(lang)) "سرعت دانلود" else "Download Speed"

    fun trafficSortUploadSpeed(lang: AppLanguage): String = if (isChinese(lang)) "上传速率" else
        if (isRtl(lang)) "سرعت آپلود" else "Upload Speed"

    fun trafficSortName(lang: AppLanguage): String = if (isChinese(lang)) "应用名称" else
        if (isRtl(lang)) "نام برنامه" else "App Name"

    fun trafficSortOrderAsc(lang: AppLanguage): String = if (isChinese(lang)) "升序" else
        if (isRtl(lang)) "صعودی" else "Ascending"

    fun trafficSortOrderDesc(lang: AppLanguage): String = if (isChinese(lang)) "降序" else
        if (isRtl(lang)) "نزولی" else "Descending"

    fun trafficResetStats(lang: AppLanguage): String = if (isChinese(lang)) "重置统计" else
        if (isRtl(lang)) "صفر کردن آمار" else "Reset Statistics"

    fun trafficResetConfirmTitle(lang: AppLanguage): String = if (isChinese(lang)) "重置应用流量统计" else
        if (isRtl(lang)) "بازنشانی آمار مصرف شبکه" else "Reset Network Statistics"

    fun trafficResetConfirmBody(lang: AppLanguage): String = if (isChinese(lang)) "清空本次监控的累计流量？不会重置 VPN 连接。" else
        if (isRtl(lang)) "آیا از صفر کردن کلیه شمارنده‌های مصرف ترافیک برنامه‌ها در این نشست اطمینان دارید؟" else "Are you sure you want to reset all per-app traffic counters for this session?"

    fun trafficSearchPlaceholder(lang: AppLanguage): String = if (isChinese(lang)) "搜索应用名称或包名" else
        if (isRtl(lang)) "جستجوی برنامه یا نام پکیج…" else "Search apps or packages…"


    fun trafficSharedUid(lang: AppLanguage, count: Int): String = if (isChinese(lang)) "$count 个应用共享统计" else
        if (isRtl(lang)) "$count برنامه با آمار مشترک" else "$count apps · shared counters"

    fun trafficScope(lang: AppLanguage): String = if (isChinese(lang)) "共享 UID 的应用合并统计，无法区分各应用流量。路由标签依据已保存设置，修改后需重新连接生效。" else
        if (isRtl(lang)) "برنامه‌های دارای UID مشترک یک آمار دارند. برچسب مسیر بر اساس تنظیمات ذخیره‌شده است؛ تغییرات پس از اتصال مجدد اعمال می‌شوند." else
            "Apps sharing a UID share one counter. Route labels reflect saved settings; reconnect to apply changes."

    fun trafficVpnRouted(lang: AppLanguage): String = if (isChinese(lang)) "配置为 VPN" else
        if (isRtl(lang)) "تنظیم برای ${ltr("VPN")}" else "Configured for VPN"

    fun trafficBypassed(lang: AppLanguage): String = if (isChinese(lang)) "配置为绕过" else
        if (isRtl(lang)) "تنظیم برای دور زدن تونل" else "Configured to bypass"

    fun trafficEmptyNoData(lang: AppLanguage): String = if (isChinese(lang)) "当前监控尚未记录应用流量。" else
        if (isRtl(lang)) "هنوز مصرف داده‌ای برای برنامه‌ها در این نشست ثبت نشده است." else "No application network traffic recorded in this session yet."

    fun trafficEmptyNoMatches(lang: AppLanguage, query: String): String = if (isChinese(lang)) "没有匹配“$query”的应用" else
        if (isRtl(lang)) "هیچ برنامه‌ای مطابق با «$query» یافت نشد." else "No apps matching \"$query\""

    fun trafficPause(lang: AppLanguage): String = if (isChinese(lang)) "暂停" else
        if (isRtl(lang)) "توقف موقت" else "Pause"

    fun trafficResume(lang: AppLanguage): String = if (isChinese(lang)) "继续" else
        if (isRtl(lang)) "ادامه" else "Resume"

    // ── App Traffic Monitor Permission Banner ───────────────────────────────
    fun trafficPermissionRequiredTitle(lang: AppLanguage): String = if (isChinese(lang)) "需要使用情况访问权限" else
        if (isRtl(lang)) "مجوز دسترسی به داده‌های مصرف لازم است" else "Usage Access Permission Required"

    fun trafficPermissionRequiredBody(lang: AppLanguage): String = if (isChinese(lang)) "Android 需要使用情况访问权限才能提供其他应用的流量统计。" else
        if (isRtl(lang)) "سیستم‌عامل اندروید برای خواندن و نمایش ترافیک مصرفی اپلیکیشن‌ها نیاز به مجوز «دسترسی به داده‌های مصرف» (Usage Access) دارد."
        else "Android requires \"Usage Access\" permission to monitor and display per-app network traffic."

    fun trafficGrantPermission(lang: AppLanguage): String = if (isChinese(lang)) "前往授权" else
        if (isRtl(lang)) "اعطای مجوز در تنظیمات" else "Grant Permission"

    // ── Speed Chart ──────────────────────────────────────────────────────────
    fun speedChartLiveTraffic(lang: AppLanguage): String = if (isChinese(lang)) "VPN 速率" else
        if (isRtl(lang)) "ترافیک زنده" else "Live Traffic"

    fun speedChartPeakDl(lang: AppLanguage, rate: String): String = if (isChinese(lang)) "下载峰值：$rate" else
        if (isRtl(lang)) "بیشینه دانلود: $rate" else "Peak DL: $rate"

    fun speedChartDlShort(lang: AppLanguage): String = if (isChinese(lang)) "下载" else
        if (isRtl(lang)) "دانلود" else "DL"

    fun speedChartUlShort(lang: AppLanguage): String = if (isChinese(lang)) "上传" else
        if (isRtl(lang)) "آپلود" else "UL"

    fun speedChartNow(lang: AppLanguage): String = if (isChinese(lang)) "现在" else
        if (isRtl(lang)) "اکنون" else "now"

    // ── Navigation Tabs ──────────────────────────────────────────────────────
    fun navHome(lang: AppLanguage): String = if (isChinese(lang)) "连接" else if (isRtl(lang)) "خانه" else "Home"
    fun navTraffic(lang: AppLanguage): String = if (isChinese(lang)) "流量" else if (isRtl(lang)) "مصرف" else "Traffic"
    fun navLogs(lang: AppLanguage): String = if (isChinese(lang)) "日志" else if (isRtl(lang)) "گزارش‌ها" else "Logs"
    fun navSettings(lang: AppLanguage): String = if (isChinese(lang)) "设置" else if (isRtl(lang)) "تنظیمات" else "Settings"

    // ── Pre-connection & Status ──────────────────────────────────────────────
    fun readyToConnect(lang: AppLanguage, name: String): String = if (isChinese(lang)) "已准备连接 $name" else
        if (isRtl(lang)) "آماده اتصال به «$name»" else "Ready to connect to $name"

    // ── Form Validation Strings ──────────────────────────────────────────────
    fun fieldRequired(lang: AppLanguage): String = if (isChinese(lang)) "请填写此项" else if (isRtl(lang)) "این فیلد اجباری است" else "This field is required"
    fun invalidMtuRange(lang: AppLanguage): String = if (isChinese(lang)) "MTU 范围为 576–1500" else if (isRtl(lang)) "مقدار MTU باید بین ۵۷۶ تا ۱۵۰۰ باشد" else "MTU must be between 576 and 1500"

    // ── Log Search & Actions ─────────────────────────────────────────────────
    fun searchLogsPlaceholder(lang: AppLanguage): String = if (isChinese(lang)) "搜索日志…" else if (isRtl(lang)) "جستجو در متن لاگ‌ها…" else "Search logs…"
    fun logsCleared(lang: AppLanguage): String = if (isChinese(lang)) "日志已清空" else if (isRtl(lang)) "لاگ‌ها پاک شدند" else "Logs cleared"
    // ── Actionable Error BottomSheet ─────────────────────────────────────────
    fun actionableErrorTitle(lang: AppLanguage): String = if (isChinese(lang)) "连接失败" else if (isRtl(lang)) "خطا در برقراری اتصال امن" else "Connection Failed"
    fun retryConnection(lang: AppLanguage): String = if (isChinese(lang)) "重试连接" else if (isRtl(lang)) "تلاش مجدد" else "Retry Connection"
    fun editCredentials(lang: AppLanguage): String = if (isChinese(lang)) "编辑配置" else if (isRtl(lang)) "اصلاح تنظیمات و رمز" else "Edit Settings"
    fun viewErrorLogs(lang: AppLanguage): String = if (isChinese(lang)) "查看诊断日志" else if (isRtl(lang)) "مشاهده گزارش خطا (لاگ)" else "View Error Logs"
    fun dismiss(lang: AppLanguage): String = if (isChinese(lang)) "关闭" else if (isRtl(lang)) "بستن" else "Dismiss"

    // Profile editing and certificate picker messages.
    fun profileSaveFailed(lang: AppLanguage): String = if (isChinese(lang)) "保存失败，请检查字段、所选文件和存储。已保留编辑内容。" else if (isRtl(lang)) "ذخیره نشد. فیلدها، فایل‌ها و فضای ذخیره‌سازی را بررسی کنید. تغییرات شما حفظ شده‌اند." else "Could not save. Check the fields, selected files and storage. Your edits are still here."
    fun forgetCertificateFailed(lang: AppLanguage): String = if (isChinese(lang)) "无法移除证书，已保留原有信任设置。" else if (isRtl(lang)) "حذف گواهی انجام نشد. تنظیمات اعتماد قبلی حفظ شده است." else "Could not forget the certificate. The saved trust was preserved."
    fun deleteProfileFailed(lang: AppLanguage): String = if (isChinese(lang)) "无法删除配置，已保留编辑内容。" else if (isRtl(lang)) "حذف پروفایل انجام نشد. تغییرات شما حفظ شده‌اند." else "Could not delete this profile. Your edits are still here."
    fun profileNameExample(lang: AppLanguage): String = if (isChinese(lang)) "例如：工作 VPN" else if (isRtl(lang)) "مثلاً شبکه کاری" else "e.g. Work VPN"
    fun savedPasswordHint(lang: AppLanguage): String = if (isChinese(lang)) "留空保留已保存的密码；关闭“保存密码”可将其移除。" else if (isRtl(lang)) "برای حفظ رمز ذخیره‌شده خالی بگذارید. برای حذف، ذخیره رمز را خاموش کنید." else "Leave blank to keep the saved password. Turn off Save password to remove it."
    fun clearPassword(lang: AppLanguage): String = if (isChinese(lang)) "清除密码" else if (isRtl(lang)) "پاک کردن رمز" else "Clear password"
    fun hidePassword(lang: AppLanguage): String = if (isChinese(lang)) "隐藏密码" else if (isRtl(lang)) "پنهان کردن رمز" else "Hide password"
    fun showPassword(lang: AppLanguage): String = if (isChinese(lang)) "显示密码" else if (isRtl(lang)) "نمایش رمز" else "Show password"
    fun savedTokenHint(lang: AppLanguage): String = if (isChinese(lang)) "留空保留已保存的令牌；禁用软件令牌可将其移除。" else if (isRtl(lang)) "برای حفظ توکن ذخیره‌شده خالی بگذارید. برای حذف، توکن نرم‌افزاری را غیرفعال کنید." else "Leave blank to keep the saved token. Disable software token to remove it."
    fun savePassword(lang: AppLanguage): String = if (isChinese(lang)) "保存密码" else if (isRtl(lang)) "ذخیره رمز" else "Save password"
    fun savePasswordHint(lang: AppLanguage): String = if (isChinese(lang)) "在此设备加密保存密码；关闭后移除已保存的密码。" else if (isRtl(lang)) "رمز را در این دستگاه رمزگذاری کنید. با خاموش کردن، رمز ذخیره‌شده حذف می‌شود." else "Encrypt the password on this device. Turn off to remove the saved password."
    fun useDtls(lang: AppLanguage): String = if (isChinese(lang)) "使用 DTLS（UDP）" else if (isRtl(lang)) "استفاده از DTLS (UDP)" else "Use DTLS (UDP)"
    fun useDtlsHint(lang: AppLanguage): String = if (isChinese(lang)) "网络允许时使用快速 UDP 数据通道" else if (isRtl(lang)) "در صورت امکان از کانال سریع UDP استفاده می‌شود" else "Fast UDP data channel when network allows"
    fun enableIpv6(lang: AppLanguage): String = if (isChinese(lang)) "启用 IPv6" else if (isRtl(lang)) "فعال کردن IPv6" else "Enable IPv6"
    fun enableIpv6Hint(lang: AppLanguage): String = if (isChinese(lang)) "网关的 IPv6 无法正常使用时可关闭" else if (isRtl(lang)) "اگر IPv6 دروازه کار نمی‌کند، خاموش کنید" else "Turn off if your gateway advertises broken IPv6"
    fun allowLegacyCiphers(lang: AppLanguage): String = if (isChinese(lang)) "允许旧加密算法" else if (isRtl(lang)) "اجازه الگوریتم‌های قدیمی" else "Allow legacy ciphers"
    fun legacyCiphersHint(lang: AppLanguage): String = if (isChinese(lang)) "仅用于必须使用旧加密算法的网关" else if (isRtl(lang)) "فقط برای دروازه‌های بسیار قدیمی" else "Only for very old gateways with outdated crypto"
    fun customDns(lang: AppLanguage): String = if (isChinese(lang)) "自定义 DNS" else if (isRtl(lang)) "DNS سفارشی" else "Custom DNS"
    fun customDnsHint(lang: AppLanguage): String = if (isChinese(lang)) "仅在服务器未下发 DNS 时使用；每行一个 IP，最多三个。" else if (isRtl(lang)) "فقط وقتی سرور DNS ارائه نمی‌کند؛ حداکثر سه IP، هر کدام در یک خط." else "Fallback when the gateway supplies no DNS; up to three IP addresses, one per line."
    fun userAgentOverride(lang: AppLanguage): String = if (isChinese(lang)) "自定义 User-Agent（可选）" else if (isRtl(lang)) "User-Agent سفارشی (اختیاری)" else "User agent override (optional)"
    fun serverPin(lang: AppLanguage): String = if (isChinese(lang)) "服务器公钥指纹" else if (isRtl(lang)) "اثر انگشت کلید عمومی سرور" else "Server public-key pin"
    fun serverPinHint(lang: AppLanguage): String = if (isChinese(lang)) "填写管理员核实的指纹；指定 CA 或指纹校验失败会拒绝连接。" else if (isRtl(lang)) "اثر انگشت را با مدیر بررسی کنید؛ شکست بررسی CA یا اثر انگشت اتصال را رد می‌کند." else "Verify the pin with your administrator. A failed CA or pin check rejects the connection."
    fun pinnedCertificate(lang: AppLanguage): String = if (isChinese(lang)) "已固定的证书" else if (isRtl(lang)) "گواهی تثبیت‌شده" else "Pinned Certificate"
    fun forgetCertificate(lang: AppLanguage): String = if (isChinese(lang)) "移除此证书信任" else if (isRtl(lang)) "حذف اعتماد به این گواهی" else "Forget this certificate"
    fun selectedFile(lang: AppLanguage): String = if (isChinese(lang)) "已选择文件" else if (isRtl(lang)) "فایل انتخاب‌شده" else "Selected file"
    fun chooseFile(lang: AppLanguage): String = if (isChinese(lang)) "选择文件" else if (isRtl(lang)) "انتخاب فایل" else "Choose a file"
    fun essentialConnection(lang: AppLanguage): String = if (isChinese(lang)) "服务器与协议" else if (isRtl(lang)) "مشخصات سرور و پروتکل" else "Essential Connection"
    fun credentialsSecurity(lang: AppLanguage): String = if (isChinese(lang)) "凭据与安全" else if (isRtl(lang)) "احراز هویت و گواهی‌ها" else "Credentials & Security"
    fun transportNetwork(lang: AppLanguage): String = if (isChinese(lang)) "传输与网络" else if (isRtl(lang)) "تنظیمات کانال انتقال داده" else "Transport & Network"
    fun protocolTuning(lang: AppLanguage): String = if (isChinese(lang)) "握手与协议参数" else if (isRtl(lang)) "پارامترهای پیشرفته هندشیک" else "Handshake & Protocol Tuning"
    fun unsavedChanges(lang: AppLanguage): String = if (isChinese(lang)) "未保存的更改" else if (isRtl(lang)) "تغییرات ذخیره نشده" else "Unsaved Changes"
    fun discardChanges(lang: AppLanguage): String = if (isChinese(lang)) "放弃更改" else if (isRtl(lang)) "لغو تغییرات" else "Discard"
    fun keepEditing(lang: AppLanguage): String = if (isChinese(lang)) "继续编辑" else if (isRtl(lang)) "ادامه ویرایش" else "Keep Editing"
    fun discardInvalidProfile(lang: AppLanguage): String = if (isChinese(lang)) "配置尚不完整或存在无效字段，是否放弃更改并离开？" else if (isRtl(lang)) "پروفایل ناقص یا نامعتبر است. تغییرات لغو شود؟" else "The profile has incomplete or invalid fields. Discard changes and leave?"
    fun removeFile(lang: AppLanguage, label: String): String = if (isChinese(lang)) "移除$label" else if (isRtl(lang)) "حذف $label" else "Remove $label"
    fun selectFile(lang: AppLanguage, label: String): String = if (isChinese(lang)) "选择$label" else if (isRtl(lang)) "انتخاب $label" else "Select $label"
}
