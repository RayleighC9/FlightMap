/**
 * @file
 * @brief Functions for GRIB2 Product Definition Templates used in
 * Section 4 - the Product Definition Section (PDS).
 *
 * Each Template has three parts:
 * 1. The number of entries in the templ (mappdslen).
 * 2. A map of the templ (mappds), which contains the number of
 * octets in which to pack each of the templ values.
 * 3. A logical value (needext) that indicates whether the Template
 * needs to be extended. In some cases the number of entries in a
 * templ can vary depending upon values specified in the "static"
 * part of the templ. (See Template 4.3 as an example).
 *
 * @note Array mappds contains the number of octets in which the
 * corresponding templ values will be stored. A negative value in
 * mappds is used to indicate that the corresponding templ entry
 * can contain negative values. This information is used later when
 * packing (or unpacking) the templ data values. Negative data
 * values in GRIB are stored with the left most bit set to one, and a
 * negative number of octets value in mappds[] indicates that this
 * possibility should be considered. The number of octets used to
 * store the data value in this case would be the absolute value of
 * the negative value in mappds.
 *
 * ### Program History Log
 * Date | Programmer | Comments
 * -----|------------|---------
 * 2001-06-28 | Gilbert | Initial
 * 2009-01-14 | Vuong | Changed structure name templ to gtemplate
 * 2009-12-15 | Vuong | Added Product Definition Templates 4.31, 4.15
 * 2010-08-03 | Vuong | Added Product Definition Template 4.42 and 4.43
 * 2010-12-08 | Vuong | Corrected Product Definition Template 4.42 and 4.43
 * 2012-03-29 | Vuong | Added Templates 4.44,4.45,4.46,4.47,4.48,4.50, 4.51,4.91,4.32 and 4.52
 * 2013-08-05 | Vuong | Corrected 4.91 and added Templates 4.33,4.34,4.53,4.54
 * 2015-10-07 | Vuong | Added Templates 4.57, 4.60, 4.61 and allow a forecast time to be negative
 * 2022-10-18 | Hartnett | Added g2c_get_pds_template() and g2c_get_pds_template_extension().
 * 2024-09-09 | Stahl | Added extension for Template 4.35
 * 2024-12-04 | Stahl | Added 55 missing templates, including those from July 2024 WMO updates.
 *
 * @author Stephen Gilbert @date 2001-06-28
 */
#include "grib2_int.h"

/**
 * Struct for PDS templ.
 */
struct pdstemplate
{
    g2int template_num;                        /**< Template number. */
    g2int mappdslen;                           /**< The number of entries in the templ. */
    g2int needext;                             /**< Does templ need extension? */
    g2int mappds[G2C_MAX_PDS_TEMPLATE_MAPLEN]; /**< Number of bytes for each templ value. */
};

/**
 * Data for struct for PDS templ.
 */
static const struct pdstemplate templatespds[G2C_MAX_PDS_TEMPLATE] =
    {
        /** 4.0: Analysis or Forecast at Horizontal Level/Layer
        at a point in time. */
        {0, 15, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** 4.1: Individual Ensemble Forecast at Horizontal Level/Layer
        at a point in time. */
        {1, 18, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** 4.2: Derived Fcst based on whole Ensemble at Horiz Level/Layer
        at a point in time. */
        {2, 17, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1}},
        /** 4.3: Derived Fcst based on Ensemble cluster over rectangular
        area at Horiz Level/Layer at a point in time. */
        {3, 31, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 1, 1, -4, -4, 4, 4, 1, -1, 4, -1, 4}},
        /** 4.4: Derived Fcst based on Ensemble cluster over circular
        area at Horiz Level/Layer at a point in time. */
        {4, 30, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 1, 1, -4, 4, 4, 1, -1, 4, -1, 4}},
        /** 4.5: Probablility Forecast at Horiz Level/Layer
        at a point in time. */
        {5, 22, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, -1, -4, -1, -4}},
        /** 4.6: Percentile Forecast at Horiz Level/Layer
        at a point in time. */
        {6, 16, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1}},
        /** 4.7: Analysis or Forecast Error at Horizontal Level/Layer
        at a point in time. */
        {7, 15, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** 4.8: Ave/Accum/etc... at Horiz Level/Layer
        in a time interval. */
        {8, 29, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.9: Probablility Forecast at Horiz Level/Layer
        in a time interval. */
        {9, 36, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, -1, -4, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.10: Percentile Forecast at Horiz Level/Layer
        in a time interval */
        {10, 30, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.11: Individual Ensemble Forecast at Horizontal Level/Layer
        in a time interval */
        {11, 32, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.12: Derived Fcst based on whole Ensemble at Horiz Level/Layer
        in a time interval */
        {12, 31, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.13: Derived Fcst based on Ensemble cluster over rectangular
        area at Horiz Level/Layer in a time interval */
        {13, 45, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 1, 1, -4, -4, 4, 4, 1, -1, 4, -1, 4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.14: Derived Fcst based on Ensemble cluster over circular
        area at Horiz Level/Layer in a time interval */
        {14, 44, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 1, 1, -4, 4, 4, 1, -1, 4, -1, 4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.15: Average, accumulation, extreme values or other statistically-processed values over a
        spatial area at a horizontal level or in a horizontal layer at a point in time */
        {15, 18, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** 4.20: Radar Product */
        {20, 19, 0, {1, 1, 1, 1, 1, -4, 4, 2, 4, 2, 1, 1, 1, 1, 1, 2, 1, 3, 2}},
        /** 4.30: Satellite Product */
        {30, 5, 1, {1, 1, 1, 1, 1}},
        /** 4.31: Satellite Product */
        {31, 5, 1, {1, 1, 1, 1, 1}},
        /** 4.40: Analysis or forecast at a horizontal level or in a horizontal layer
        at a point in time for atmospheric chemical constituents */
        {40, 16, 0, {1, 1, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** 4.41: Individual ensemble forecast, control and perturbed, at a horizontal level or
        in a horizontal layer at a point in time for atmospheric chemical constituents */
        {41, 19, 0, {1, 1, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** 4.42: Average, accumulation, and/or extreme values or other statistically-processed values
        at a horizontal level or in a horizontal layer in a continuous or non-continuous
        time interval for atmospheric chemical constituents */
        {42, 30, 1, {1, 1, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.43: Individual ensemble forecast, control and perturbed, at a horizontal level
        or in a horizontal layer in a continuous or non-continuous
        time interval for atmospheric chemical constituents */
        {43, 33, 1, {1, 1, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.254: CCITT IA5 Character String */
        {254, 3, 0, {1, 1, 4}},
        /** 4.1000: Cross section of analysis or forecast
        at a point in time */
        {1000, 9, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4}},
        /** 4.1001: Cross section of Ave/Accum/etc... analysis or forecast
        in a time interval */
        {1001, 16, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.1001: Cross section of Ave/Accum/etc... analysis or forecast
        over latitude or longitude */
        {1002, 15, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, 1, 1, 4, 4, 2}},
        /** 4.1100: Hovmoller-type grid w/ no averaging or other
        statistical processing */
        {1100, 15, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** 4.1100: Hovmoller-type grid with averaging or other
        statistical processing */
        {1101, 22, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.32:Simulate (synthetic) Satellite Product */
        {32, 10, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1}},
        /** 4.44: Analysis or forecast at a horizontal level or in a horizontal layer
        at a point in time for Aerosol */
        {44, 21, 0, {1, 1, 2, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -2, 1, -1, -4, 1, -1, -4}},
        /** 4.45: Individual ensemble forecast, control and
        perturbed,  at a horizontal level or in a horizontal layer
        at a point in time for Aerosol */
        {45, 24, 0, {1, 1, 2, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** 4.46: Ave or Accum or Extreme value at level/layer
        at horizontal level or in a horizontal in a continuous or
        non-continuous time interval for Aerosol */
        {46, 35, 1, {1, 1, 2, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** 4.47: Individual ensemble forecast, control and
        perturbed, at horizontal level or in a horizontal
        in a continuous or non-continuous time interval for Aerosol. */
        {47, 38, 1, {1, 1, 1, 2, 1, -1, -4, -1, -4, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /**             PDT 4.48
                    4.48: Analysis or forecast at a horizontal level or in a horizontal layer
                    at a point in time for Optical Properties of Aerosol */
        {48, 26, 0, {1, 1, 2, 1, -1, -4, -1, -4, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},

        /**             VALIDATION --- PDT 4.50
                    4.50: Analysis or forecast of multi component parameter or
                    matrix element at a point in time. */
        {50, 21, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 4, 4, 4, 4}},

        /**             VALIDATION --- PDT 4.52
                    4.52: Analysis or forecast of Wave parameters
                    at the Sea surface at a point in time. */
        {52, 15, 0, {1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4}},

        /** 4.51: Categorical forecasts at a horizontal level or
        in a horizontal layer at a point in time. */
        {51, 16, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1}},

        /** 4.91: Categorical forecasts at a horizontal level or
        in a horizontal layer at a point in time
        in a continuous or non-continuous time interval. */
        {91, 36, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, -1, -4, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.33  (07/29/2013)
    4.33: Individual ensemble forecast, control, perturbed,
    at a horizontal level or in a  horizontal layer
    at a point in time for simulated (synthetic) Satellite data. */
        {33, 18, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, 2, 2, 2, -1, -4, 1, 1, 1}},
        /** PDT 4.34  (07/29/2013)
    4.34: Individual ensemble forecast, control, perturbed,
    at a horizontal level or in a  horizontal layer,in a continuous or
    non-continuous interval for simulated (synthetic) Satellite data. */
        {34, 32, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, 2, 2, 2, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.53  (07/29/2013)
    4.53:  Partitioned parameters at
    horizontal level or horizontal layer
    at a point in time. */
        {53, 19, 1, {1, 1, 1, 1, 4, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.54  (07/29/2013)
    4.54: Individual ensemble forecast, control, perturbed,
    at a horizontal level or in a  horizontal layer
    at a point in time for partitioned parameters. */
        {54, 22, 1, {1, 1, 1, 1, 4, 2, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.57  (10/07/2015)
    4.57: Analysis or Forecast at a horizontal or in a
    horizontal layer at a point in time for
    atmospheric chemical constituents based on
    a distribution function. */
        {57, 7, 1, {1, 1, 2, 2, 2, 2, 1}},
        /** PDT 4.60  (10/07/2015)
    4.60: Individual ensemble reforecast, control and perturbed,
    at a horizontal level or in a horizontal layer
    at a point in time. */
        {60, 24, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1}},
        /** PDT 4.61  (10/07/2015)
    4.61: Individual ensemble reforecast, control and perturbed,
    at a horizontal level or in a  horizontal layer
    in a continuous or non-continuous time interval. */
        {61, 38, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /**             VALIDATION --- PDT 4.35
                PDT 4.35  (10/07/2015)
                4.35: Individual ensemble reforecast, control and perturbed,
                at a horizontal level or in a  horizontal layer
                in a continuous or non-continuous time interval. */
        {35, 6, 1, {1, 1, 1, 1, 1, 1}},
        /** PDT 4.49 (12/04/2024)
        4.49: Individual Ensemble Forecast, Control and Perturbed,
        at a horizontal level or in a horizontal layer at a point in time
        for Optical Properties of Aerosol for Optical Properties of Aerosol */
        {49, 29, 0, {1, 1, 2, 1, -1, -4, -1, -4, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.55 (12/04/2024)
        4.55: Spatio-temporal changing tiles
        at a horizontal level or horizontal layer at a point in time */
        {55, 21, 0, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.58 (12/04/2024)
        4.58: Individual Ensemble Forecast, Control and Perturbed, at a
        horizontal level or in a horizontal layer at a point in time interval for
        Atmospheric Chemical Constituents based on a distribution function */
        {58, 7, 1, {1, 1, 2, 2, 2, 2, 1}},
        /** PDT 4.59 (12/04/2024)
        4.59: Individual Ensemble Forecast, Control and Perturbed, at a horizontal level or in
        a horizontal layer at a point in time interval for Spatio-Temporal changing tile parameters */
        {59, 24, 0, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.62 (12/04/2024)
        4.62: Average, Accumulation and/or Extreme values or other
        Statistically-processed values at a horizontal level or in a horizontal
        layer in a continuous or non-continuous time interval for spatio-temporal
        changing tiles at a horizontal level or horizontal layer at a point in time */
        {62, 35, 1, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.63 (12/04/2024)
        4.63: Individual ensemble forecast, control and perturbed,
        at a horizontal level or in a horizontal layer in a continuous or
        non-continuous time interval for spatio-temporal changing tiles */
        {63, 38, 1, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.67 (12/04/2024)
        4.67: Average, Accumulation, and/or Extreme values or Other
        statistically-processed values at a horizontal level or in a
        horizontal layer in a continuous or non-continuous time interval for
        Atmospheric Chemical Constituents based on a distribution function */
        {67, 7, 1, {1, 1, 2, 2, 2, 2, 1}},
        /** PDT 4.68 (12/04/2024)
        4.68: Individual ensemble forecast, control and perturbed, at a horizontal level
        or in a horizontal layer in a continuous or non-continuous time interval
        for Atmospheric Chemical Constituents based on a distribution function */
        {68, 7, 1, {1, 1, 2, 2, 2, 2, 1}},
        /** PDT 4.70 (12/04/2024)
        4.70: Post-processing Analysis or Forecast at a
        horizontal level or in a horizontal layer at a point in time */
        {70, 19, 0, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.71 (12/04/2024)
        4.71: Post-processing Individual Ensemble Forecast, Control and
        Perturbed, at a horizontal level or in a horizontal layer at a point in time */
        {71, 21, 0, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.72 (12/04/2024)
        4.72: Post-processing Average, Accumulation, Extreme values
        or other Statistically processed values at a horizontal level or in
        a horizontal layer in a continuous or non-continuous time interval */
        {72, 32, 1, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.73 (12/04/2024)
        4.73: Post-processing Individual Ensemble Forecast, Control and Perturbed, at a
        horizontal level or in a horizontal layer in a continuous or non-continuous time interval */
        {73, 34, 1, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.76 (12/04/2024)
        4.76: Analysis or forecast at a horizontal level or in a horizontal layer at a point in
        time for atmospheric chemical constituents with source or sink */
        {76, 17, 0, {1, 1, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.77 (12/04/2024)
        4.77: Individual ensemble forecast, control and perturbed, at a horizontal level or in
        a horizontal layer at a point in time for atmospheric chemical constituents with source or sink */
        {77, 20, 0, {1, 1, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.78 (12/04/2024)
        4.78: Average, accumulation, and/or extreme values or other statistically
        processed values at a horizontal level or in a horizontal layer in a continuous or
        non-continuous time interval for atmospheric chemical constituents with source or sink */
        {78, 31, 1, {1, 1, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.79 (12/04/2024)
        4.79: Individual ensemble forecast, control and perturbed, at a horizontal level or in a
        horizontal layer in a continuous or non-continuous time
        interval for atmospheric chemical constituents with source or sink */
        {79, 34, 1, {1, 1, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.80 (12/04/2024)
        4.80: Analysis or forecast at a horizontal level or in a horizontal layer
        at a point in time for optical properties of aerosol with source or sink */
        {80, 27, 0, {1, 1, 2, 1, 1, -1, -4, -1, -4, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.81 (12/04/2024)
        4.81: Individual ensemble forecast, control and perturbed, at a horizonal level
        or in a horizontal layer at a point in time for optical properties of aerosol with source or sink */
        {81, 30, 0, {1, 1, 2, 1, 1, -1, -4, -1, -4, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.82 (12/04/2024)
        4.82: Average, accumulation, and/or extreme values or other statistically processed values
        at a horizontal level or in a horizontal layer in a continuous
        or non-continuous time interval for aerosol with source or sink */
        {82, 36, 1, {1, 1, 2, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.83 (12/04/2024)
        4.83: Individual ensemble forecast, control and perturbed, at a horizontal level or in a
        horizontal layer in a continuous or non-continuous time interval for aerosol with source or sink */
        {83, 40, 1, {1, 1, 1, 2, 1, 1, -1, -4, -1, -4, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.84 (12/04/2024)
        4.84: Average, accumulation, and/or extreme values or other statistically processed values
        at a horizontal level or in a horizontal layer in a continuous
        or non-continuous time interval for aerosol with source or sink */
        {84, 39, 1, {1, 1, 2, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.85 (12/04/2024)
        4.85: Individual ensemble forecast, control and perturbed, at a horizontal level
        or in a horizontal layer in a continuous or non-continuous time interval for aerosol */
        {85, 38, 1, {1, 1, 2, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.86 (12/04/2024)
        4.86: Quantile forecasts at a horizontal level or in a horizontal layer at a point in time */
        {86, 17, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 2}},
        /** PDT 4.87 (12/04/2024)
        4.87: Quantile forecasts at a horizontal level or in a horizontal layer
        in a continuous or non-continuous time interval */
        {87, 31, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 2, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.88 (12/04/2024)
        4.88: Analysis or forecast at a horizontal level or in a horizontal layer at a specified local time */
        {88, 24, 1, {1, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.89 (12/04/2024)
        4.89: Post-processed quantile forecasts at a horizontal level or in a horizontal layer at a point in time */
        {89, 20, 0, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 2}},
        /** PDT 4.90 (12/04/2024)
        4.90: Post-processed quantile forecasts at a horizontal level or in a horizontal layer in a continuous 
        or non-continuous time interval */
        {90, 34, 1, {1, 1, 2, 2, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 2, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.92 (12/04/2024)
        4.92: Individual ensemble forecast, control and perturbed, at a horizontal 
        level or in a horizontal layer at a specified local time. */
        {92, 27, 1, {1, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.93 (12/04/2024)
        4.93: Post-processing analysis or forecast at a horizontal level or in a horizontal layer at a specified local time */
        {93, 27, 1, {1, 1, 2, 2, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.94 (12/04/2024)
        4.94: Post-processing individual ensemble forecast, control and perturbed, at a horizontal level
        or in a horizontal layer at a specified local time */
        {94, 30, 1, {1, 1, 2, 2, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.95 (12/04/2024)
        4.95: Average, accumulation, extreme values or other statistically processed value
        at a horizontal level or in a horizontal layer at a local time */
        {95, 28, 1, {1, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.96 (12/04/2024)
        4.96: Average, accumulation, extreme values or other statistically processed values of an individual ensemble forecast,
        control and perturbed, at a horizontal level or in a horizontal layer at a local time */
        {96, 31, 1, {1, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.97 (12/04/2024)
        4.97: Average, accumulation, extreme values or other statistically processed values of post-processing analysis or forecast
        at a horizontal level or in a horizontal layer at a local time */
        {97, 31, 1, {1, 1, 2, 2, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.98 (12/04/2024)
        4.98: Average, accumulation, extreme values or other statistically processed values of a post-processing individual 
        ensemble forecast, control and perturbed, at a horizontal level or in a horizontal layer at a local time */
        {98, 34, 1, {1, 1, 2, 2, 1, 1, 1, 1, 1, -1, -4, 1, -1, -4, 1, 1, 1, 1, 1, 4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, -4, 1, 1, 4}},
        /** PDT 4.99 (12/04/2024)
        4.99: Analysis or forecast at a horizontal level or in a horizontal layer at a point in time for wave 2D spectra 
        with explicit list of frequencies and directions */
        {99, 14, 1, {1, 1, 2, 2, 2, 2, 1, 1, 1, 2, 1, 1, -4, -1}},
        /** PDT 4.100 (12/04/2024)
        4.100: Individual ensemble forecast, control and perturbed, at a horizontal level or in a horizontal layer at a 
        point in time for wave 2D spectra with explicit list of frequencies and directions */
        {100, 17, 1, {1, 1, 2, 2, 2, 2, 1, 1, 1, 2, 1, 1, -4, 1, 1, 1, -1}},
        /** PDT 4.103 (12/04/2024)
        4.103: Analysis or forecast at a horizontal level or in a horizontal layer at a point in time 
        for waves selected by period range */
        {103, 20, 0, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.104 (12/04/2024)
        4.104: Individual ensemble forecast, control and perturbed, at a horizontal level or in a horizontal layer at a point
        in time for waves selected by period range */
        {104, 23, 0, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.108 (12/04/2024)
        4.108: Analysis or forecast at a horizontal level or in a horizontal layer at a point in time for generic optical products */
        {108, 20, 0, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.109 (12/04/2024)
        4.109: Individual ensemble forecast, control and perturbed, at a horizontal level or in a horizontal layer at a 
        point in time for generic optical products */
        {109, 23, 0, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.110 (12/04/2024)
        4.110: Average, accumulation, extreme values or other statistically processed values at a horizontal level or
        in a horizontal layer in a continuous or non-continuous time interval for generic optical products */
        {110, 34, 1, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.111 (12/04/2024)
        4.111: Individual ensemble forecast, control and perturbed, at a horizontal level or in a horizontal layer,
        in a continuous or non-continuous interval for generic optical products */
        {111, 37, 1, {1, 1, 1, -1, -4, -1, -4, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.113 (12/04/2024)
        4.113: Generalized tiles at a horizontal level or horizontal layer at a point in time */
        {113, 7, 1, {1, 1, 1, 2, 1, 1, 1}},
        /** PDT 4.114 (12/04/2024)
        4.114: Average, accumulation, and/or extreme values or other statistically processed values on generalized tiles at a 
        horizontal level or in a horizontal layer in a continuous or non-continuous time interval */
        {114, 7, 1, {1, 1, 1, 2, 1, 1, 1}},
        /** PDT 4.115 (12/04/2024)
        4.115: Individual ensemble forecast, control and perturbed on generalized tiles at a horizontal level or in a horizontal 
        layer at a point in time */
        {115, 7, 1, {1, 1, 1, 2, 1, 1, 1}},
        /** PDT 4.116 (12/04/2024)
        4.116: Individual ensemble forecast, control and perturbed on generalized tiles at a horizontal level or in a horizontal 
        layer in a continuous or non-continuous time interval */
        {116, 7, 1, {1, 1, 1, 2, 1, 1, 1}},
        /** PDT 4.117 (12/04/2024)
        4.117: Individual large ensemble forecast, control and perturbed, at a horizontal
        level or in a horizontal layer at a point in time */
        {117, 18, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 4, 4}},
        /** PDT 4.118 (12/04/2024)
        4.118: Individual large ensemble forecast, control and perturbed, at a horizontal
        level or in a horizontal layer at a point in time */
        {118, 32, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 4, 4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.119 (12/04/2024)
        4.119: Probability forecasts from large ensemble at a horizontal level or in a
        horizontal layer at a point in time */
        {119, 24, 0, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 4, 1, 1, 1, -1, -4, -1, -4}},
        /** PDT 4.120 (12/04/2024)
        4.120: Probability forecasts from large ensemble at a horizontal level or in a
        horizontal layer in a continuous or non-continuous time interval */
        {120, 38, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 4, 1, 1, 1, -1, -4, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.121 (12/04/2024)
        4.121: Probability forecasts from large ensembles with spatiotemporal processing
        based on focal (moving window) statistics at a horizontal level or in a horizontal layer at a point in time */
        {121, 26, 1, {1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 4, 1, 1, 1, -1, -4, -1, -4, 1, 1}},
        /** PDT 4.124 (12/04/2024)
        4.124: Analysis or forecast at a horizontal level or in a horizontal layer at a point in time for radionuclides */
        {124, 32, 0, {1, 1, 2, 1, 2, 2, 2, 2, 2, 1, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4}},
        /** PDT 4.125 (12/04/2024)
        4.125: Individual ensemble forecast, control and perturbed, at a horizontal
        level or in a horizontal layer at a point in time for radionuclides */
        {125, 35, 0, {1, 1, 2, 1, 2, 2, 2, 2, 2, 1, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1}},
        /** PDT 4.126 (12/04/2024)
        4.126: Average, accumulation, or extreme values or other statistically processed values at a horizontal level or in a horizontal 
        layer in a continuous or non-continuous time interval for radionuclides */
        {126, 47, 1, {1, 1, 2, 1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
        /** PDT 4.127 (12/04/2024)
        4.127: Individual ensemble forecast, control and perturbed, at a horizontal
        level or in a horizontal layer in a continuous or non-continuous time interval for radionuclides */
        {127, 50, 1, {1, 1, 2, 1, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1, 2, 1, 1, -4, 1, -1, -4, 1, -1, -4, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 4, 1, 1, 1, 4, 1, 4}},
};

/**
 * This function returns the index of specified Product Definition
 * Template in array templates.
 *
 * @param number The number of the Product Definition
 * Template that is being requested.
 *
 * @return Index of PDT in array templates, if templ
 * exists. -1, otherwise.
 *
 * @author Stephen Gilbert @date 2001-06-28
 */
static g2int
getpdsindex(g2int number)
{
    g2int j, getpdsindex = -1;

    for (j = 0; j < G2C_MAX_PDS_TEMPLATE; j++)
    {
        if (number == templatespds[j].template_num)
        {
            getpdsindex = j;
            return getpdsindex;
        }
    }

    return getpdsindex;
}

/**
 * This subroutine returns PDS templ information for a specified
 * Product Definition Template. The number of entries in the
 * templ is returned along with a map of the number of octets
 * occupied by each entry. Also, a flag is returned to indicate
 * whether the templ would need to be extended.
 *
 * This function allocates memory for the gtemplate struct, which must
 * be freed by the caller.
 *
 * @param number the number of the Product Definition
 * Template that is being requested.
 *
 * @return Pointer to the returned templ struct. Returns NULL
 * pointer if templ not found.
 *
 * @author Stephen Gilbert @date 2000-05-11
 */
gtemplate *
getpdstemplate(g2int number)
{
    g2int index;
    gtemplate *ntempl;

    index = getpdsindex(number);

    if (index != -1)
    {
        ntempl = (gtemplate *)malloc(sizeof(gtemplate));
        ntempl->type = 4;
        ntempl->num = templatespds[index].template_num;
        ntempl->maplen = templatespds[index].mappdslen;
        ntempl->needext = templatespds[index].needext;
        ntempl->map = (g2int *)templatespds[index].mappds;
        ntempl->extlen = 0;
        ntempl->ext = NULL;
        return ntempl;
    }
    else
    {
        printf("getpdstemplate: PDS Template 4.%d not defined.\n", (int)number);
        return NULL;
    }

    return NULL;
}

/**
 * This subroutine generates the remaining octet map for a given
 * Product Definition Template, if required. Some Templates can vary
 * depending on data values given in an earlier part of the Template,
 * and it is necessary to know some of the earlier entry values to
 * generate the full octet map of the Template.
 *
 * This function allocates memory in the ext field of the gtemplate
 * struct. This memory must be freed by the caller.
 *
 * @param number number of the Product Definition Template 4.NN that
 * is being requested.
 * @param list The list of values for each entry in the the Product
 * Definition Template.
 *
 * @return Pointer to the returned templ struct. Returns NULL
 * pointer if templ not found.
 *
 * @author Stephen Gilbert @date 2000-05-11
 */
gtemplate *
extpdstemplate(g2int number, g2int *list)
{
    gtemplate *ntempl;
    g2int index, i, j, k, l;

    index = getpdsindex(number);
    if (index == -1)
        return NULL;

    ntempl = getpdstemplate(number);

    if (!ntempl->needext)
        return ntempl;

    if (number == 3)
    {
        ntempl->extlen = list[26];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < ntempl->extlen; i++)
        {
            ntempl->ext[i] = 1;
        }
    }
    else if (number == 4)
    {
        ntempl->extlen = list[25];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < ntempl->extlen; i++)
        {
            ntempl->ext[i] = 1;
        }
    }
    else if (number == 8)
    {
        if (list[21] > 1)
        {
            ntempl->extlen = (list[21] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[21]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[23 + k];
                }
            }
        }
    }
    else if (number == 9)
    {
        if (list[28] > 1)
        {
            ntempl->extlen = (list[28] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[28]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[30 + k];
                }
            }
        }
    }
    else if (number == 10)
    {
        if (list[22] > 1)
        {
            ntempl->extlen = (list[22] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[22]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[24 + k];
                }
            }
        }
    }
    else if (number == 11)
    {
        if (list[24] > 1)
        {
            ntempl->extlen = (list[24] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[24]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[26 + k];
                }
            }
        }
    }
    else if (number == 12)
    {
        if (list[23] > 1)
        {
            ntempl->extlen = (list[23] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[23]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[25 + k];
                }
            }
        }
    }
    else if (number == 13)
    {
        ntempl->extlen = ((list[37] - 1) * 6) + list[26];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        if (list[37] > 1)
        {
            for (j = 2; j <= list[37]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[39 + k];
                }
            }
        }
        l = (list[37] - 1) * 6;
        if (l < 0)
            l = 0;
        for (i = 0; i < list[26]; i++)
        {
            ntempl->ext[l + i] = 1;
        }
    }
    else if (number == 14)
    {
        ntempl->extlen = ((list[36] - 1) * 6) + list[25];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        if (list[36] > 1)
        {
            for (j = 2; j <= list[36]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[38 + k];
                }
            }
        }
        l = (list[36] - 1) * 6;
        if (l < 0)
            l = 0;
        for (i = 0; i < list[25]; i++)
        {
            ntempl->ext[l + i] = 1;
        }
    }
    else if (number == 30)
    {
        ntempl->extlen = list[4] * 5;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[4]; i++)
        {
            l = i * 5;
            ntempl->ext[l] = 2;
            ntempl->ext[l + 1] = 2;
            ntempl->ext[l + 2] = 1;
            ntempl->ext[l + 3] = 1;
            ntempl->ext[l + 4] = 4;
        }
    }
    else if (number == 31)
    {
        ntempl->extlen = list[4] * 5;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[4]; i++)
        {
            l = i * 5;
            ntempl->ext[l] = 2;
            ntempl->ext[l + 1] = 2;
            ntempl->ext[l + 2] = 2;
            ntempl->ext[l + 3] = 1;
            ntempl->ext[l + 4] = 4;
        }
    }
    else if (number == 42)
    {
        if (list[22] > 1)
        {
            ntempl->extlen = (list[22] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[22]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[24 + k];
                }
            }
        }
    }
    else if (number == 43)
    {
        if (list[25] > 1)
        {
            ntempl->extlen = (list[25] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[25]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[27 + k];
                }
            }
        }
    }
    else if (number == 32)
    {
        ntempl->extlen = list[9] * 5;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[9]; i++)
        {
            l = i * 5;
            ntempl->ext[l] = 2;
            ntempl->ext[l + 1] = 2;
            ntempl->ext[l + 2] = 2;
            ntempl->ext[l + 3] = -1;
            ntempl->ext[l + 4] = -4;
        }
    }
    else if (number == 46)
    {
        if (list[27] > 1)
        {
            ntempl->extlen = (list[27] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[27]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[29 + k];
                }
            }
        }
    }
    else if (number == 47)
    {
        if (list[30] > 1)
        {
            ntempl->extlen = (list[30] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[30]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[32 + k];
                }
            }
        }
    }
    else if (number == 51)
    {
        ntempl->extlen = list[15] * 6;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[15]; i++)
        {
            l = i * 6;
            ntempl->ext[l] = 1;
            ntempl->ext[l + 1] = 1;
            ntempl->ext[l + 2] = -1;
            ntempl->ext[l + 3] = -4;
            ntempl->ext[l + 4] = -1;
            ntempl->ext[l + 5] = -4;
        }
    }
    else if (number == 33)
    {
        ntempl->extlen = list[9];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < ntempl->extlen; i++)
        {
            ntempl->ext[i] = 1;
        }
    }
    else if (number == 34)
    {
        ntempl->extlen = ((list[24] - 1) * 6) + list[9];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        if (list[24] > 1)
        {
            for (j = 2; j <= list[24]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[26 + k];
                }
            }
        }
        l = (list[24] - 1) * 6;
        if (l < 0)
            l = 0;
        for (i = 0; i < list[9]; i++)
        {
            ntempl->ext[l + i] = 1;
        }
    }
    else if (number == 53)
    {
        ntempl->extlen = list[3];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < ntempl->extlen; i++)
        {
            ntempl->ext[i] = 1;
        }
    }
    else if (number == 54)
    {
        ntempl->extlen = list[3];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < ntempl->extlen; i++)
        {
            ntempl->ext[i] = 1;
        }
    }
    else if (number == 91)
    {
        ntempl->extlen = ((list[28] - 1) * 6) + list[15];
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        if (list[28] > 1)
        {
            for (j = 2; j <= list[28]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[30 + k];
                }
            }
        }
        l = (list[29] - 1) * 6;
        if (l < 0)
            l = 0;
        for (i = 0; i < list[15]; i++)
        {
            ntempl->ext[l + i] = 1;
        }
    }
    /* PDT 4.57  (10/07/2015) */
    else if (number == 57)
    {
        ntempl->extlen = list[6] * 15;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            l = i * 15;
            ntempl->ext[l] = 1;
            ntempl->ext[l + 1] = -4;
            ntempl->ext[l + 2] = 1;
            ntempl->ext[l + 3] = 1;
            ntempl->ext[l + 4] = 1;
            ntempl->ext[l + 5] = 2;
            ntempl->ext[l + 6] = 1;
            ntempl->ext[l + 7] = 1;
            ntempl->ext[l + 8] = -4;
            ntempl->ext[l + 9] = 1;
            ntempl->ext[l + 10] = -1;
            ntempl->ext[l + 11] = -4;
            ntempl->ext[l + 12] = 1;
            ntempl->ext[l + 13] = -1;
            ntempl->ext[l + 14] = -4;
        }
    }
    /* PDT 4.61  (10/07/2015) */
    else if (number == 61)
    {
        if (list[30] > 1)
        {
            ntempl->extlen = (list[30] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[30]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[32 + k];
                }
            }
        }
    }
    /* PDT 4.35  (10/07/2015) */
    else if (number == 35)
    {
        ntempl->extlen = list[5] * 5;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[5]; i++)
        {
            l = i * 5;
            ntempl->ext[l] = 2;
            ntempl->ext[l + 1] = 2;
            ntempl->ext[l + 2] = 2;
            ntempl->ext[l + 3] = 1;
            ntempl->ext[l + 4] = 4;
        }
    }
    /* PDT 4.58 (12/04/2024) */
    else if (number == 58)
    {
        k = list[6] * 2;
        ntempl->extlen = k + 16;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            l = i * 2;
            ntempl->ext[l] = -1;
            ntempl->ext[l + 1] = -4;
        }
        ntempl->ext[k] = 1;
        ntempl->ext[k + 1] = 1;
        ntempl->ext[k + 2] = 1;
        ntempl->ext[k + 3] = 2;
        ntempl->ext[k + 4] = 1;
        ntempl->ext[k + 5] = 1;
        ntempl->ext[k + 6] = -4;
        ntempl->ext[k + 7] = 1;
        ntempl->ext[k + 8] = -1;
        ntempl->ext[k + 9] = -4;
        ntempl->ext[k + 10] = 1;
        ntempl->ext[k + 11] = -1;
        ntempl->ext[k + 12] = -4;
        ntempl->ext[k + 13] = 1;
        ntempl->ext[k + 14] = 1;
        ntempl->ext[k + 15] = 1;
    }
    /* PDT 4.62 (12/04/2024) */
    else if (number == 62)
    {
        if (list[27] > 1)
        {
            ntempl->extlen = (list[27] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[27]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[29 + k];
                }
            }
        }
    }
    /* PDT 4.63 (12/04/2024) */
    else if (number == 63)
    {
        if (list[30] > 1)
        {
            ntempl->extlen = (list[30] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[30]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[32 + k];
                }
            }
        }
    }
    /* PDT 4.67 (12/04/2024) */
    else if (number == 67)
    {
        k = list[6] * 2;
        ntempl->extlen = k + 27;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            l = i * 2;
            ntempl->ext[l] = -1;
            ntempl->ext[l + 1] = -4;
        }
        ntempl->ext[k] = 1;
        ntempl->ext[k + 1] = 1;
        ntempl->ext[k + 2] = 1;
        ntempl->ext[k + 3] = 2;
        ntempl->ext[k + 4] = 1;
        ntempl->ext[k + 5] = 1;
        ntempl->ext[k + 6] = -4;
        ntempl->ext[k + 7] = 1;
        ntempl->ext[k + 8] = -1;
        ntempl->ext[k + 9] = -4;
        ntempl->ext[k + 10] = 1;
        ntempl->ext[k + 11] = -1;
        ntempl->ext[k + 12] = -4;
        ntempl->ext[k + 13] = 2;
        ntempl->ext[k + 14] = 1;
        ntempl->ext[k + 15] = 1;
        ntempl->ext[k + 16] = 1;
        ntempl->ext[k + 17] = 1;
        ntempl->ext[k + 18] = 1;
        ntempl->ext[k + 19] = 1;
        ntempl->ext[k + 20] = 4;
        ntempl->ext[k + 21] = 1;
        ntempl->ext[k + 22] = 1;
        ntempl->ext[k + 23] = 1;
        ntempl->ext[k + 24] = 4;
        ntempl->ext[k + 25] = 1;
        ntempl->ext[k + 26] = 4;
    }
    /* PDT 4.68 (12/04/2024) */
    else if (number == 68)
    {
        k = list[6] * 2;
        ntempl->extlen = k + 30;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            l = i * 2;
            ntempl->ext[l] = -1;
            ntempl->ext[l + 1] = -4;
        }
        ntempl->ext[k] = 1;
        ntempl->ext[k + 1] = 1;
        ntempl->ext[k + 2] = 1;
        ntempl->ext[k + 3] = 2;
        ntempl->ext[k + 4] = 1;
        ntempl->ext[k + 5] = 1;
        ntempl->ext[k + 6] = -4;
        ntempl->ext[k + 7] = 1;
        ntempl->ext[k + 8] = -1;
        ntempl->ext[k + 9] = -4;
        ntempl->ext[k + 10] = 1;
        ntempl->ext[k + 11] = -1;
        ntempl->ext[k + 12] = -4;
        ntempl->ext[k + 13] = 1;
        ntempl->ext[k + 14] = 1;
        ntempl->ext[k + 15] = 1;
        ntempl->ext[k + 16] = 2;
        ntempl->ext[k + 17] = 1;
        ntempl->ext[k + 18] = 1;
        ntempl->ext[k + 19] = 1;
        ntempl->ext[k + 20] = 1;
        ntempl->ext[k + 21] = 1;
        ntempl->ext[k + 22] = 1;
        ntempl->ext[k + 23] = 2;
        ntempl->ext[k + 24] = 1;
        ntempl->ext[k + 25] = 1;
        ntempl->ext[k + 26] = 1;
        ntempl->ext[k + 27] = 4;
        ntempl->ext[k + 28] = 1;
        ntempl->ext[k + 29] = 4;
    }
    /* PDT 4.72 (12/04/2024) */
    else if (number == 72)
    {
        if (list[24] > 1)
        {
            ntempl->extlen = (list[24] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[24]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[26 + k];
                }
            }
        }
    }
    /* PDT 4.73 (12/04/2024) */
    else if (number == 73)
    {
        if (list[27] > 1)
        {
            ntempl->extlen = (list[27] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[27]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[29 + k];
                }
            }
        }
    }
    /* PDT 4.78 (12/04/2024) */
    else if (number == 78)
    {
        if (list[23] > 1)
        {
            ntempl->extlen = (list[23] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[23]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[25 + k];
                }
            }
        }
    }
    /* PDT 4.79 (12/04/2024) */
    else if (number == 79)
    {
        if (list[26] > 1)
        {
            ntempl->extlen = (list[26] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[26]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[28 + k];
                }
            }
        }
    }
    /* PDT 4.82 (12/04/2024) */
    else if (number == 82)
    {
        if (list[28] > 1)
        {
            ntempl->extlen = (list[28] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[28]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[30 + k];
                }
            }
        }
    }
    /* PDT 4.83 (12/04/2024) */
    else if (number == 83)
    {
        if (list[31] > 1)
        {
            ntempl->extlen = (list[31] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[31]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[34 + k];
                }
            }
        }
    }
    /* PDT 4.84 (12/04/2024) */
    else if (number == 84)
    {
        if (list[31] > 1)
        {
            ntempl->extlen = (list[31] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[31]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[33 + k];
                }
            }
        }
    }
    /* PDT 4.85 (12/04/2024) */
    else if (number == 85)
    {
        if (list[30] > 1)
        {
            ntempl->extlen = (list[30] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[30]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[32 + k];
                }
            }
        }
    }
    /* PDT 4.87 (12/04/2024) */
    else if (number == 87)
    {
        if (list[23] > 1)
        {
            ntempl->extlen = (list[23] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[23]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[25 + k];
                }
            }
        }
    }
    /* PDT 4.88 (12/04/2024) */
    else if (number == 88)
    {
        if (list[12] > 1)
        {
            ntempl->extlen = (list[12] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[12]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[13 + k];
                }
            }
        }
    }
    /* PDT 4.90 (12/04/2024) */
    else if (number == 90)
    {
        if (list[26] > 1)
        {
            ntempl->extlen = (list[26] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[26]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[28 + k];
                }
            }
        }
    }
    /* PDT 4.92 (12/04/2024) */
    else if (number == 92)
    {
        if (list[15] > 1)
        {
            ntempl->extlen = (list[15] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[15]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[16 + k];
                }
            }
        }
    }
    /* PDT 4.93 (12/04/2024) */
    else if (number == 93)
    {
        if (list[15] > 1)
        {
            ntempl->extlen = (list[15] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[15]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[16 + k];
                }
            }
        }
    }
    /* PDT 4.94 (12/04/2024) */
    else if (number == 94)
    {
        if (list[18] > 1)
        {
            ntempl->extlen = (list[18] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[18]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[19 + k];
                }
            }
        }
    }
    /* PDT 4.95 (12/04/2024) */
    else if (number == 95)
    {
        if (list[16] > 1)
        {
            ntempl->extlen = (list[16] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[16]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[17 + k];
                }
            }
        }
    }
    /* PDT 4.96 (12/04/2024) */
    else if (number == 96)
    {
        if (list[19] > 1)
        {
            ntempl->extlen = (list[19] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[19]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[20 + k];
                }
            }
        }
    }
    /* PDT 4.97 (12/04/2024) */
    else if (number == 97)
    {
        if (list[19] > 1)
        {
            ntempl->extlen = (list[19] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[19]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[20 + k];
                }
            }
        }
    }
    /* PDT 4.98 (12/04/2024) */
    else if (number == 98)
    {
        if (list[22] > 1)
        {
            ntempl->extlen = (list[22] - 1) * 11;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[22]; j++)
            {
                l = (j - 2) * 11;
                for (k = 0; k < 11; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[23 + k];
                }
            }
        }
    }
    /* PDT 4.99 (12/04/2024) */
    else if (number == 99)
    {
        j = list[3];
        k = list[5];
        ntempl->extlen = j + k + 1;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < j; i++)
        {
            ntempl->ext[i] = -4;
        }
        ntempl->ext[j] = -1;
        for (i = 0; i < k; i++)
        {
            ntempl->ext[j + 1 + i] = -4;
        }
    }
    /* PDT 4.100 (12/04/2024) */
    else if (number == 100)
    {
        j = list[3];
        k = list[5];
        ntempl->extlen = j + k + 1;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < j; i++)
        {
            ntempl->ext[i] = -4;
        }
        ntempl->ext[j] = -1;
        for (i = 0; i < k; i++)
        {
            ntempl->ext[j + 1 + i] = -4;
        }
    }
    /* PDT 4.110 (12/04/2024) */
    else if (number == 110)
    {
        if (list[26] > 1)
        {
            ntempl->extlen = (list[26] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[26]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[28 + k];
                }
            }
        }
    }
    /* PDT 4.111 (12/04/2024) */
    else if (number == 111)
    {
        if (list[29] > 1)
        {
            ntempl->extlen = (list[29] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[29]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[31 + k];
                }
            }
        }
    }
    /* PDT 4.113 (12/04/2024) */
    else if (number == 113)
    {
        ntempl->extlen = list[6] + 16;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            ntempl->ext[i] = 1;
        }
        l = list[6];
        ntempl->ext[l] = 1;
        ntempl->ext[l + 1] = 1;
        ntempl->ext[l + 2] = 16;
        ntempl->ext[l + 3] = 1;
        ntempl->ext[l + 4] = 1;
        ntempl->ext[l + 5] = 1;
        ntempl->ext[l + 6] = 2;
        ntempl->ext[l + 7] = 1;
        ntempl->ext[l + 8] = 1;
        ntempl->ext[l + 9] = -4;
        ntempl->ext[l + 10] = 1;
        ntempl->ext[l + 11] = -1;
        ntempl->ext[l + 12] = -4;
        ntempl->ext[l + 13] = 1;
        ntempl->ext[l + 14] = -1;
        ntempl->ext[l + 15] = -4;
    }
    /* PDT 4.114 (12/04/2024) */
    else if (number == 114)
    {
        ntempl->extlen = list[6] + 30;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            ntempl->ext[i] = 1;
        }
        l = list[6];
        ntempl->ext[l] = 1;
        ntempl->ext[l + 1] = 1;
        ntempl->ext[l + 2] = 16;
        ntempl->ext[l + 3] = 1;
        ntempl->ext[l + 4] = 1;
        ntempl->ext[l + 5] = 1;
        ntempl->ext[l + 6] = 2;
        ntempl->ext[l + 7] = 1;
        ntempl->ext[l + 8] = 1;
        ntempl->ext[l + 9] = -4;
        ntempl->ext[l + 10] = 1;
        ntempl->ext[l + 11] = -1;
        ntempl->ext[l + 12] = -4;
        ntempl->ext[l + 13] = 1;
        ntempl->ext[l + 14] = -1;
        ntempl->ext[l + 15] = -4;
        ntempl->ext[l + 16] = 2;
        ntempl->ext[l + 17] = 1;
        ntempl->ext[l + 18] = 1;
        ntempl->ext[l + 19] = 1;
        ntempl->ext[l + 20] = 1;
        ntempl->ext[l + 21] = 1;
        ntempl->ext[l + 22] = 1;
        ntempl->ext[l + 23] = 4;
        ntempl->ext[l + 24] = 1;
        ntempl->ext[l + 25] = 1;
        ntempl->ext[l + 26] = 1;
        ntempl->ext[l + 27] = 4;
        ntempl->ext[l + 28] = 1;
        ntempl->ext[l + 29] = 4;
    }
    else if (number == 115)
    {
        ntempl->extlen = list[6] + 19;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            ntempl->ext[i] = 1;
        }
        l = list[6];
        ntempl->ext[l] = 1;
        ntempl->ext[l + 1] = 1;
        ntempl->ext[l + 2] = 16;
        ntempl->ext[l + 3] = 1;
        ntempl->ext[l + 4] = 1;
        ntempl->ext[l + 5] = 1;
        ntempl->ext[l + 6] = 2;
        ntempl->ext[l + 7] = 1;
        ntempl->ext[l + 8] = 1;
        ntempl->ext[l + 9] = -4;
        ntempl->ext[l + 10] = 1;
        ntempl->ext[l + 11] = -1;
        ntempl->ext[l + 12] = -4;
        ntempl->ext[l + 13] = 1;
        ntempl->ext[l + 14] = -1;
        ntempl->ext[l + 15] = -4;
        ntempl->ext[l + 16] = 1;
        ntempl->ext[l + 17] = 4;
        ntempl->ext[l + 18] = 4;
    }
    /* PDT 4.116 (12/04/2024) */
    else if (number == 116)
    {
        ntempl->extlen = list[6] + 33;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[6]; i++)
        {
            ntempl->ext[i] = 1;
        }
        l = list[6];
        ntempl->ext[l] = 1;
        ntempl->ext[l + 1] = 1;
        ntempl->ext[l + 2] = 16;
        ntempl->ext[l + 3] = 1;
        ntempl->ext[l + 4] = 1;
        ntempl->ext[l + 5] = 1;
        ntempl->ext[l + 6] = 2;
        ntempl->ext[l + 7] = 1;
        ntempl->ext[l + 8] = 1;
        ntempl->ext[l + 9] = -4;
        ntempl->ext[l + 10] = 1;
        ntempl->ext[l + 11] = -1;
        ntempl->ext[l + 12] = -4;
        ntempl->ext[l + 13] = 1;
        ntempl->ext[l + 14] = -1;
        ntempl->ext[l + 15] = -4;
        ntempl->ext[l + 16] = 1;
        ntempl->ext[l + 17] = 4;
        ntempl->ext[l + 18] = 4;
        ntempl->ext[l + 19] = 2;
        ntempl->ext[l + 20] = 1;
        ntempl->ext[l + 21] = 1;
        ntempl->ext[l + 22] = 1;
        ntempl->ext[l + 23] = 1;
        ntempl->ext[l + 24] = 1;
        ntempl->ext[l + 25] = 1;
        ntempl->ext[l + 26] = 4;
        ntempl->ext[l + 27] = 1;
        ntempl->ext[l + 28] = 1;
        ntempl->ext[l + 29] = 1;
        ntempl->ext[l + 30] = 4;
        ntempl->ext[l + 31] = 1;
        ntempl->ext[l + 32] = 4;
    }
    /* PDT 4.118 (12/04/2024) */
    else if (number == 118)
    {
        if (list[24] > 1)
        {
            ntempl->extlen = (list[24] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[24]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[26 + k];
                }
            }
        }
    }
    /* PDT 4.120 (12/04/2024) */
    else if (number == 120)
    {
        if (list[30] > 1)
        {
            ntempl->extlen = (list[30] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[30]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[32 + k];
                }
            }
        }
    }
    /* PDT 4.121 (12/04/2024) */
    else if (number == 121)
    {
        ntempl->extlen = list[25] * 9;
        ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
        for (i = 0; i < list[25]; i++)
        {
            l = i * 9;
            ntempl->ext[l] = -4;
            ntempl->ext[l + 1] = 1;
            ntempl->ext[l + 2] = 2;
            ntempl->ext[l + 3] = 2;
            ntempl->ext[l + 4] = 1;
            ntempl->ext[l + 5] = 1;
            ntempl->ext[l + 6] = 1;
            ntempl->ext[l + 7] = 4;
            ntempl->ext[l + 8] = 4;
        }
    }
    /* PDT 4.126 (12/04/2024) */
    else if (number == 126)
    {
        if (list[39] > 1)
        {
            ntempl->extlen = (list[39] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[39]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[41 + k];
                }
            }
        }
    }
    /* PDT 4.127 (12/04/2024) */
    else if (number == 127)
    {
        if (list[42] > 1)
        {
            ntempl->extlen = (list[42] - 1) * 6;
            ntempl->ext = (g2int *)malloc(sizeof(g2int) * ntempl->extlen);
            for (j = 2; j <= list[42]; j++)
            {
                l = (j - 2) * 6;
                for (k = 0; k < 6; k++)
                {
                    ntempl->ext[l + k] = ntempl->map[44 + k];
                }
            }
        }
    }
    return ntempl;
}

/**
 * Get pds templ extension information.
 *
 * @param pds_template_num The pds templ number.
 * @param templ Pointer to array that contains the templ values.
 * @param extlen Pointer that gets the length of the extension. Ignored if NULL.
 * @param ext Pointer that gets templ extension array, if there is
 * one. Memory must be allocated by the caller. Ignored if NULL.
 *
 * @return
 * - ::G2C_NOERROR No error.
 * - ::G2C_EINVAL Invalid input.
 * - ::G2C_ENOTEMPLATE Template not found.
 * - ::G2C_ENOMEM Out of memory.
 *
 * @author Ed Hartnett @date 10/16/22
 */
int
g2c_get_pds_template_extension(int pds_template_num, int *templ,
                               int *extlen, int *ext)
{
    int j, t;

    /* Check input. */
    if (!templ)
        return G2C_EINVAL;

    /* Look through the array of templates to find a matching one. */
    for (j = 0; j < G2C_MAX_PDS_TEMPLATE; j++)
    {
        if (pds_template_num == templatespds[j].template_num)
        {
            /* Is there an extension to this templ? */
            if (templatespds[j].needext)
            {
                gtemplate *gt;
                g2int *template8;
                int e;

                /* Copy templ to g2int for extpdstemplate() function. */
                if (!(template8 = (g2int *)malloc(sizeof(g2int) * templatespds[j].mappdslen)))
                    return G2C_ENOMEM;
                for (t = 0; t < templatespds[j].mappdslen; t++)
                    template8[t] = templ[t];
                if (!(gt = extpdstemplate(pds_template_num, template8)))
                    return G2C_ENOTEMPLATE;
                free(template8);
                if (extlen)
                    *extlen = gt->extlen;
                if (ext)
                    for (e = 0; e < gt->extlen; e++)
                        ext[e] = gt->ext[e];
                free(gt->ext);
                free(gt);
            }
            else
            {
                if (extlen)
                    *extlen = 0;
            }

            /* Done. */
            return G2C_NOERROR;
        }
    }

    /* If we didn't find a templ, return an error. */
    return G2C_ENOTEMPLATE;
}

/**
 * Get PDS templ information.
 *
 * The PDS templ consists of a templ map, its length, and, for
 * some templates, an extra extension map, and its length. If an
 * extension is needed, use g2c_get_pds_template_extension() to get
 * it.
 *
 * @param pds_template_num The PDS templ number.
 * @param maplen Pointer that gets the length of the map. Ignored if
 * NULL.
 * @param map Pointer that gets the map as an array of int. Memory
 * must be allocated by caller. Ignored if NULL.
 * @param needext Pointer that a non-zero value if an extension to
 * this templ is needed. Ignored if NULL.
 *
 * @return
 * - ::G2C_NOERROR No error.
 * - ::G2C_ENOTEMPLATE Template not found.
 *
 * @author Ed Hartnett @date 10/18/22
 */
int
g2c_get_pds_template(int pds_template_num, int *maplen, int *map, int *needext)
{
    int j, m;

    /* Look through the array of templates to find a matching one. */
    for (j = 0; j < G2C_MAX_PDS_TEMPLATE; j++)
    {
        if (pds_template_num == templatespds[j].template_num)
        {
            /* Copy maplen and map if the caller wants them. */
            if (maplen)
                *maplen = templatespds[j].mappdslen;
            if (map)
                for (m = 0; m < templatespds[j].mappdslen; m++)
                    map[m] = templatespds[j].mappds[m];
            if (needext)
                *needext = templatespds[j].needext;

            /* Done. */
            return G2C_NOERROR;
        }
    }

    /* If we didn't find a templ, return an error. */
    return G2C_ENOTEMPLATE;
}

/**
 * Get initial length (number of entries) in static part of 
 * PDS templ.
 *
 * @param pds_template_num The PDS templ number.
 * @param maplen Pointer that gets the length of the map. Ignored if
 * NULL.
 *
 * @return
 * - ::G2C_NOERROR No error.
 * - ::G2C_ENOTEMPLATE Template not found.
 *
 * @author Alyson Stahl @date 01/21/25
 */
int
g2c_get_pdt_len(int pds_template_num, int *maplen)
{
    int j;

    /* Look through the array of templates to find a matching one. */
    for (j = 0; j < G2C_MAX_PDS_TEMPLATE; j++)
    {
        if (pds_template_num == templatespds[j].template_num)
        {
            if (maplen)
                *maplen = templatespds[j].mappdslen;

            return G2C_NOERROR;
        }
    }

    /* If we didn't find a templ, return an error. */
    return G2C_ENOTEMPLATE;
}