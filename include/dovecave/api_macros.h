/*
 * Iteration over the names of a choice, for dovecave/api.h. Not an application interface.
 * FOR_EACH of Zephyr cannot run inside of another FOR_EACH.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef DOVECAVE_API_MACROS_H_
#define DOVECAVE_API_MACROS_H_

/*
 * DC_API_NAMES_3(_, red, green, blue) is "red" "|" "green" "|" "blue", and
 * DC_API_ENUM_2(led_, red, green) is led_red, led_green. The last one ignores more arguments.
 */
#define DC_API_NAMES_0(_p, ...) ""
#define DC_API_NAMES_1(_p, _x, ...) #_x
#define DC_API_NAMES_2(_p, _x, ...) #_x "|" DC_API_NAMES_1(_p, __VA_ARGS__)
#define DC_API_NAMES_3(_p, _x, ...) #_x "|" DC_API_NAMES_2(_p, __VA_ARGS__)
#define DC_API_NAMES_4(_p, _x, ...) #_x "|" DC_API_NAMES_3(_p, __VA_ARGS__)
#define DC_API_NAMES_5(_p, _x, ...) #_x "|" DC_API_NAMES_4(_p, __VA_ARGS__)
#define DC_API_NAMES_6(_p, _x, ...) #_x "|" DC_API_NAMES_5(_p, __VA_ARGS__)
#define DC_API_NAMES_7(_p, _x, ...) #_x "|" DC_API_NAMES_6(_p, __VA_ARGS__)
#define DC_API_NAMES_8(_p, _x, ...) #_x "|" DC_API_NAMES_7(_p, __VA_ARGS__)
#define DC_API_NAMES_9(_p, _x, ...) #_x "|" DC_API_NAMES_8(_p, __VA_ARGS__)
#define DC_API_NAMES_10(_p, _x, ...) #_x "|" DC_API_NAMES_9(_p, __VA_ARGS__)
#define DC_API_NAMES_11(_p, _x, ...) #_x "|" DC_API_NAMES_10(_p, __VA_ARGS__)
#define DC_API_NAMES_12(_p, _x, ...) #_x "|" DC_API_NAMES_11(_p, __VA_ARGS__)
#define DC_API_NAMES_13(_p, _x, ...) #_x "|" DC_API_NAMES_12(_p, __VA_ARGS__)
#define DC_API_NAMES_14(_p, _x, ...) #_x "|" DC_API_NAMES_13(_p, __VA_ARGS__)
#define DC_API_NAMES_15(_p, _x, ...) #_x "|" DC_API_NAMES_14(_p, __VA_ARGS__)
#define DC_API_NAMES_16(_p, _x, ...) #_x "|" DC_API_NAMES_15(_p, __VA_ARGS__)
#define DC_API_NAMES_17(_p, _x, ...) #_x "|" DC_API_NAMES_16(_p, __VA_ARGS__)
#define DC_API_NAMES_18(_p, _x, ...) #_x "|" DC_API_NAMES_17(_p, __VA_ARGS__)
#define DC_API_NAMES_19(_p, _x, ...) #_x "|" DC_API_NAMES_18(_p, __VA_ARGS__)
#define DC_API_NAMES_20(_p, _x, ...) #_x "|" DC_API_NAMES_19(_p, __VA_ARGS__)
#define DC_API_NAMES_21(_p, _x, ...) #_x "|" DC_API_NAMES_20(_p, __VA_ARGS__)
#define DC_API_NAMES_22(_p, _x, ...) #_x "|" DC_API_NAMES_21(_p, __VA_ARGS__)
#define DC_API_NAMES_23(_p, _x, ...) #_x "|" DC_API_NAMES_22(_p, __VA_ARGS__)
#define DC_API_NAMES_24(_p, _x, ...) #_x "|" DC_API_NAMES_23(_p, __VA_ARGS__)
#define DC_API_NAMES_25(_p, _x, ...) #_x "|" DC_API_NAMES_24(_p, __VA_ARGS__)
#define DC_API_NAMES_26(_p, _x, ...) #_x "|" DC_API_NAMES_25(_p, __VA_ARGS__)
#define DC_API_NAMES_27(_p, _x, ...) #_x "|" DC_API_NAMES_26(_p, __VA_ARGS__)
#define DC_API_NAMES_28(_p, _x, ...) #_x "|" DC_API_NAMES_27(_p, __VA_ARGS__)
#define DC_API_NAMES_29(_p, _x, ...) #_x "|" DC_API_NAMES_28(_p, __VA_ARGS__)
#define DC_API_NAMES_30(_p, _x, ...) #_x "|" DC_API_NAMES_29(_p, __VA_ARGS__)
#define DC_API_NAMES_31(_p, _x, ...) #_x "|" DC_API_NAMES_30(_p, __VA_ARGS__)
#define DC_API_NAMES_32(_p, _x, ...) #_x "|" DC_API_NAMES_31(_p, __VA_ARGS__)
#define DC_API_ENUM_0(_p, ...) _p
#define DC_API_ENUM_1(_p, _x, ...) _p##_x
#define DC_API_ENUM_2(_p, _x, ...) _p##_x, DC_API_ENUM_1(_p, __VA_ARGS__)
#define DC_API_ENUM_3(_p, _x, ...) _p##_x, DC_API_ENUM_2(_p, __VA_ARGS__)
#define DC_API_ENUM_4(_p, _x, ...) _p##_x, DC_API_ENUM_3(_p, __VA_ARGS__)
#define DC_API_ENUM_5(_p, _x, ...) _p##_x, DC_API_ENUM_4(_p, __VA_ARGS__)
#define DC_API_ENUM_6(_p, _x, ...) _p##_x, DC_API_ENUM_5(_p, __VA_ARGS__)
#define DC_API_ENUM_7(_p, _x, ...) _p##_x, DC_API_ENUM_6(_p, __VA_ARGS__)
#define DC_API_ENUM_8(_p, _x, ...) _p##_x, DC_API_ENUM_7(_p, __VA_ARGS__)
#define DC_API_ENUM_9(_p, _x, ...) _p##_x, DC_API_ENUM_8(_p, __VA_ARGS__)
#define DC_API_ENUM_10(_p, _x, ...) _p##_x, DC_API_ENUM_9(_p, __VA_ARGS__)
#define DC_API_ENUM_11(_p, _x, ...) _p##_x, DC_API_ENUM_10(_p, __VA_ARGS__)
#define DC_API_ENUM_12(_p, _x, ...) _p##_x, DC_API_ENUM_11(_p, __VA_ARGS__)
#define DC_API_ENUM_13(_p, _x, ...) _p##_x, DC_API_ENUM_12(_p, __VA_ARGS__)
#define DC_API_ENUM_14(_p, _x, ...) _p##_x, DC_API_ENUM_13(_p, __VA_ARGS__)
#define DC_API_ENUM_15(_p, _x, ...) _p##_x, DC_API_ENUM_14(_p, __VA_ARGS__)
#define DC_API_ENUM_16(_p, _x, ...) _p##_x, DC_API_ENUM_15(_p, __VA_ARGS__)
#define DC_API_ENUM_17(_p, _x, ...) _p##_x, DC_API_ENUM_16(_p, __VA_ARGS__)
#define DC_API_ENUM_18(_p, _x, ...) _p##_x, DC_API_ENUM_17(_p, __VA_ARGS__)
#define DC_API_ENUM_19(_p, _x, ...) _p##_x, DC_API_ENUM_18(_p, __VA_ARGS__)
#define DC_API_ENUM_20(_p, _x, ...) _p##_x, DC_API_ENUM_19(_p, __VA_ARGS__)
#define DC_API_ENUM_21(_p, _x, ...) _p##_x, DC_API_ENUM_20(_p, __VA_ARGS__)
#define DC_API_ENUM_22(_p, _x, ...) _p##_x, DC_API_ENUM_21(_p, __VA_ARGS__)
#define DC_API_ENUM_23(_p, _x, ...) _p##_x, DC_API_ENUM_22(_p, __VA_ARGS__)
#define DC_API_ENUM_24(_p, _x, ...) _p##_x, DC_API_ENUM_23(_p, __VA_ARGS__)
#define DC_API_ENUM_25(_p, _x, ...) _p##_x, DC_API_ENUM_24(_p, __VA_ARGS__)
#define DC_API_ENUM_26(_p, _x, ...) _p##_x, DC_API_ENUM_25(_p, __VA_ARGS__)
#define DC_API_ENUM_27(_p, _x, ...) _p##_x, DC_API_ENUM_26(_p, __VA_ARGS__)
#define DC_API_ENUM_28(_p, _x, ...) _p##_x, DC_API_ENUM_27(_p, __VA_ARGS__)
#define DC_API_ENUM_29(_p, _x, ...) _p##_x, DC_API_ENUM_28(_p, __VA_ARGS__)
#define DC_API_ENUM_30(_p, _x, ...) _p##_x, DC_API_ENUM_29(_p, __VA_ARGS__)
#define DC_API_ENUM_31(_p, _x, ...) _p##_x, DC_API_ENUM_30(_p, __VA_ARGS__)
#define DC_API_ENUM_32(_p, _x, ...) _p##_x, DC_API_ENUM_31(_p, __VA_ARGS__)

#endif /* DOVECAVE_API_MACROS_H_ */
