#include "store_err.h"
#include <errno.h>
#include "esp_err.h"
#include "pn_types.h"

int store_err_errno(int e)
{
    switch (e) {
    case ENOENT: case ENOTDIR: return PN_E_NOTFOUND;
    case EEXIST: case ENOTEMPTY: return PN_E_EXIST;
    case ENOSPC: return PN_E_NOSPACE;
    case ENOMEM: return PN_E_NOMEM;
    case EINVAL: case ENAMETOOLONG: return PN_E_ARG;
    /* 文件开着不许删改、开太多、拿目录当文件，都是「现在不能这么做」 */
    case EACCES: case EBUSY: case ENFILE: case EMFILE: case EBADF: case EISDIR: return PN_E_STATE;
    case ETIMEDOUT: return PN_E_TIMEOUT;
    default: return PN_E_IO;
    }
}

int store_err_esp(int e)
{
    switch (e) {
    case ESP_OK: return PN_OK;
    case ESP_ERR_NO_MEM: return PN_E_NOMEM;
    case ESP_ERR_INVALID_ARG: return PN_E_ARG;
    case ESP_ERR_INVALID_SIZE: return PN_E_TOOBIG;
    case ESP_ERR_INVALID_STATE: return PN_E_STATE;
    case ESP_ERR_NOT_FOUND: return PN_E_NOTFOUND;
    case ESP_ERR_NOT_SUPPORTED: return PN_E_UNSUPPORTED;
    case ESP_ERR_TIMEOUT: return PN_E_TIMEOUT;
    case ESP_ERR_INVALID_CRC: return PN_E_CRC;
    default: return PN_E_IO;
    }
}
