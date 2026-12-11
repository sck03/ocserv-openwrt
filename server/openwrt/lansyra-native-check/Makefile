# SPDX-License-Identifier: GPL-3.0-or-later
include $(TOPDIR)/rules.mk

PKG_NAME:=lansyra-native-check
PKG_VERSION:=0.18.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-3.0-or-later
PKG_BUILD_PARALLEL:=1
PKG_BUILD_FLAGS:=no-mips16

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

CMAKE_OPTIONS += -DBUILD_TESTING=OFF

define Package/lansyra-native-check
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=VPN
  TITLE:=Lansyra read-only native firmware check
  DEPENDS:=+libjson-c +libuci +libubus +libubox +libblobmsg-json +libgnutls +USE_GLIBC:libcrypt-compat
endef

define Package/lansyra-native-check/description
 Diagnostic-only build of the native management code. No init hooks, RPC,
 configuration migration, or replacement of installed service files.
endef

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/. $(PKG_BUILD_DIR)/
endef

define Package/lansyra-native-check/install
	$(INSTALL_DIR) $(1)/usr/libexec
	$(INSTALL_BIN) $(PKG_INSTALL_DIR)/usr/libexec/lansyra-native-check $(1)/usr/libexec/
endef

$(eval $(call BuildPackage,lansyra-native-check))
