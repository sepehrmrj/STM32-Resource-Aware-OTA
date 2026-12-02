
#ifndef INC_BOOT_JUMP_H_
#define INC_BOOT_JUMP_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Check whether the application has a valid
 * initial stack pointer and reset handler.
 */
bool BootJump_IsValidApplication(void);

/*
 * Stop bootloader execution and jump
 * to the application at APP_START_ADDR.
 *
 * The application must be linked to
 * the address defined in boot_config.h.
 */
void BootJump_ToApplication(void);

#ifdef __cplusplus
}
#endif

#endif /* INC_BOOT_JUMP_H_ */
