# SPDX-License-Identifier: GPL-3.0-or-later
include $(TOPDIR)/rules.mk

PKG_NAME:=lansyra-backend
PKG_VERSION:=0.18.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-3.0-or-later
PKG_BUILD_PARALLEL:=1
PKG_BUILD_FLAGS:=no-mips16

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

CMAKE_OPTIONS += -DBUILD_TESTING=OFF -DLANSYRA_STATIC_MAINTENANCE=ON

define Package/lansyra-backend
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=VPN
  TITLE:=Lansyra native OpenWrt administration and runtime
  DEPENDS:=+libjson-c +libuci +libubus +libubox +libblobmsg-json +libgnutls +USE_GLIBC:libcrypt-compat
endef

define Build/Prepare
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(CP) ./src/. $(PKG_BUILD_DIR)/
endef

define Package/lansyra-backend/install
	$(INSTALL_DIR) $(1)/usr/libexec
	$(INSTALL_BIN) $(PKG_INSTALL_DIR)/usr/libexec/lansyra-backend $(1)/usr/libexec/
	$(INSTALL_BIN) $(PKG_INSTALL_DIR)/usr/libexec/lansyra-maintenance $(1)/usr/libexec/
endef

$(eval $(call BuildPackage,lansyra-backend))
