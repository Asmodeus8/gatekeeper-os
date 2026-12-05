WIEGAND_RX_VERSION = 1.0
WIEGAND_RX_SITE = $(BR2_EXTERNAL_GATEKEEPER_PATH)/src/wiegand-rx
WIEGAND_RX_SITE_METHOD = local
WIEGAND_RX_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
