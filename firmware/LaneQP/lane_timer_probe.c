/* Identify the call that violates an arming contract on the product fixture. */
#include "qpc.h"
static volatile unsigned arm_site;
#define QTimeEvt_armX(te,n,interval) (arm_site=__LINE__, (QTimeEvt_armX)((te),(n),(interval)))
#define Q_onError lane_product_error
#include "lane_qp.c"
#undef Q_onError
_Noreturn void Q_onError(char const *module, int_t id)
{
    taskDISABLE_INTERRUPTS();
    uart_online=false;
    lane_print("PROBE time_arm_site=%u t_ms=%lu\r\n",arm_site,(unsigned long)HAL_GetTick());
    lane_product_error(module,id);
}
