/******************************************************************************
 * MIT License
 * Copyright (c) 1989-2026 A. Antonini (Dogging God in Thailand)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 ******************************************************************************/

/**
 * @file freeimg_log.h
 * @brief Customizable, thread-safe, GUI-friendly logging and error reporting
 *        engine for @c freeimg (zero @c fprintf(stderr) output by default).
 *
 * All core modules, image codecs, and bundled third-party C libraries route
 * diagnostics strictly through this module. When no callback is installed,
 * messages are silently discarded so GUI applications never leak console text.
 */

#ifndef FREEIMG_LOG_H
#define FREEIMG_LOG_H

#include "freeimg_types.h"
#include <stdarg.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Diagnostic severity levels (matching @c libdglib's @c dg_log_level). */
typedef enum freeimg_log_level {
    FREEIMG_LOG_INFO    = 0,
    FREEIMG_LOG_VERBOSE = 1,
    FREEIMG_LOG_DEBUG   = 2,
    FREEIMG_LOG_WARNING = 3,
    FREEIMG_LOG_ERROR   = 4
} freeimg_log_level;

/**
 * @brief Full reentrant log sink callback signature.
 *
 * @param fif      Associated ::freeimg_format (or ::FREEIMG_FIF_UNKNOWN).
 * @param level    Severity level of the message.
 * @param message  NUL-terminated formatted message string.
 * @param user_ctx Caller-supplied opaque context pointer.
 */
typedef void (*freeimg_log_fn)(int fif,
                               freeimg_log_level level,
                               const char *message,
                               void *user_ctx);

/**
 * @brief Legacy FreeImage-style output message callback (reentrant with @p user_ctx).
 *
 * @param fif      Associated ::freeimg_format (or ::FREEIMG_FIF_UNKNOWN).
 * @param message  NUL-terminated formatted message string.
 * @param user_ctx Caller-supplied opaque context pointer.
 */
typedef void (*freeimg_output_msg_fn)(int fif, const char *message, void *user_ctx);

/**
 * @brief Install a full level-aware log callback (pass NULL to disable logging).
 * @param fn       Callback function, or NULL to silence all log output.
 * @param user_ctx Opaque caller context pointer forwarded to @p fn.
 */
void EXPORT freeimg_log_set_callback(freeimg_log_fn fn, void *user_ctx);

/**
 * @brief Set the minimum severity level forwarded to the log callback.
 * @param min_level Messages below this severity are ignored (default: FREEIMG_LOG_WARNING).
 */
void EXPORT freeimg_log_set_level(freeimg_log_level min_level);

/**
 * @brief Get the current minimum severity level.
 * @return Active ::freeimg_log_level threshold.
 */
freeimg_log_level EXPORT freeimg_log_get_level(void);

/**
 * @brief Install a FreeImage-compatible output message callback (NULL disables).
 * @param fn       Callback function, or NULL.
 * @param user_ctx Opaque caller context pointer forwarded to @p fn.
 */
void EXPORT freeimg_set_output_message(freeimg_output_msg_fn fn, void *user_ctx);

/**
 * @brief Emit a formatted message at ::FREEIMG_LOG_ERROR severity.
 * @param fif Format ID (or ::FREEIMG_FIF_UNKNOWN).
 * @param fmt Printf-style format string.
 */
void EXPORT freeimg_output_message(int fif, const char *fmt, ...);

/**
 * @brief Emit a formatted diagnostic message at the specified severity level.
 * @param fif   Format ID (or ::FREEIMG_FIF_UNKNOWN).
 * @param level Severity level.
 * @param fmt   Printf-style format string.
 */
void EXPORT freeimg_log_msg(int fif, freeimg_log_level level, const char *fmt, ...);

/**
 * @brief Emit a formatted diagnostic message using an existing @c va_list.
 * @param fif   Format ID (or ::FREEIMG_FIF_UNKNOWN).
 * @param level Severity level.
 * @param fmt   Printf-style format string.
 * @param ap    Variable argument list.
 */
void EXPORT freeimg_log_vmsg(int fif, freeimg_log_level level, const char *fmt, va_list ap);

/**
 * @brief Emit a pre-formatted literal message string with no printf parsing.
 * @param fif   Format ID (or ::FREEIMG_FIF_UNKNOWN).
 * @param level Severity level.
 * @param msg   NUL-terminated string.
 */
void EXPORT freeimg_log_puts(int fif, freeimg_log_level level, const char *msg);

/**
 * @brief Strict ANSI C89 bounded @c vsnprintf replacement (never overflows @p dst).
 * @param dst      Destination buffer.
 * @param dst_size Capacity of @p dst in bytes (including NUL).
 * @param fmt      Printf-style format string.
 * @param ap       Variable argument list.
 * @return Number of characters written (excluding NUL).
 */
size_t EXPORT freeimg_vsnprintf(char *dst, size_t dst_size, const char *fmt, va_list ap);

/**
 * @brief Strict ANSI C89 bounded @c snprintf replacement.
 * @param dst      Destination buffer.
 * @param dst_size Capacity of @p dst in bytes (including NUL).
 * @param fmt      Printf-style format string.
 * @return Number of characters written (excluding NUL).
 */
size_t EXPORT freeimg_snprintf(char *dst, size_t dst_size, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* FREEIMG_LOG_H */
