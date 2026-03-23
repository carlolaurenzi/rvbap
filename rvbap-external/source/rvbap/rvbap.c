/* rvbap.c — rewritten for Max 9 SDK (64-bit ARM / Apple Silicon)
 *
 * Original algorithm by Ville Pulkki 1999-2003
 *   Helsinki University of Technology
 *   University of California at Berkeley
 * Reverb extension by Olaf Matthes 2003, 2007
 * Pd port by Frank Barknecht
 * Max 9 / 64-bit ARM port: updated API (ext_main, proxy_new,
 *   t_atom_long, object_alloc, sysmem, etc.)
 *
 * See copyright in LICENSE.txt
 */

#include "ext.h"        /* Max object API          */
#include "ext_obex.h"   /* object_alloc, class_new */
#include <math.h>

/* -------------------------------------------------------------------------
 * Constants
 * ------------------------------------------------------------------------- */
#define MAX_LS_SETS    100   /* maximum number of loudspeaker triplets/pairs  */
#define MAX_LS_AMOUNT   55   /* maximum number of loudspeakers                */

/* -------------------------------------------------------------------------
 * Object struct
 * All integer fields use t_atom_long (guaranteed 64-bit safe).
 * All floating-point fields use double (native Max 9 float width).
 * ------------------------------------------------------------------------- */
typedef struct _rvbap
{
    t_object    x_ob;

    /* proxy inlets (inlets 1-4, right to left) */
    void       *x_proxy[4];
    long        x_inlet;          /* which inlet received the last message   */

    /* panning parameters */
    t_atom_long x_azi;            /* azimuth  (degrees)                      */
    t_atom_long x_ele;            /* elevation (degrees)                     */
    double      x_dist;           /* distance  (1.0 … ∞)                     */
    t_atom_long x_spread;         /* spreading amount 0-100                  */

    /* outlets */
    void       *x_outlet0;        /* list — matrix~ gains                    */
    void       *x_outlet1;        /* float — actual azimuth                  */
    void       *x_outlet2;        /* float — actual elevation                */
    void       *x_outlet3;        /* float — actual spread                   */
    void       *x_outlet4;        /* float — actual distance                 */

    /* loudspeaker data */
    double      x_set_inv_matx[MAX_LS_SETS][9]; /* inverse matrices          */
    double      x_set_matx[MAX_LS_SETS][9];     /* forward matrices          */
    t_atom_long x_lsset[MAX_LS_SETS][3];        /* speaker channel numbers   */
    t_atom_long x_lsset_available;              /* 1 once configured         */
    t_atom_long x_lsset_amount;                 /* number of LS sets         */
    t_atom_long x_ls_amount;                    /* total number of speakers  */
    t_atom_long x_dimension;                    /* 2 or 3                    */

    /* spreading & reverb */
    double      x_spread_base[3];
    double      x_reverb_gs[MAX_LS_SETS];       /* equal-reverb gains        */

} t_rvbap;

/* -------------------------------------------------------------------------
 * Class pointer
 * ------------------------------------------------------------------------- */
static t_class *rvbap_class = NULL;

/* -------------------------------------------------------------------------
 * Forward declarations
 * ------------------------------------------------------------------------- */
static void  rvbap_bang   (t_rvbap *x);
static void  rvbap_int    (t_rvbap *x, t_atom_long n);
static void  rvbap_float  (t_rvbap *x, double n);
static void  rvbap_matrix (t_rvbap *x, t_symbol *s, long ac, t_atom *av);
static void  rvbap_assist (t_rvbap *x, void *b, long m, long a, char *s);
static void *rvbap_new    (t_symbol *s, long ac, t_atom *av);
static void  rvbap_free   (t_rvbap *x);

static void vbap          (double g[3], t_atom_long ls[3], t_rvbap *x);
static void additive_vbap (double *final_gs, double cartdir[3], t_rvbap *x);
static void spread_it     (t_rvbap *x, double *final_gs);
static void equal_reverb  (t_rvbap *x, double *final_gs);

static void angle_to_cart   (t_atom_long azi, t_atom_long ele, double res[3]);
static void cart_to_angle   (double cvec[3], double avec[3]);
static void cross_prod      (double v1[3], double v2[3], double v3[3]);
static void new_spread_dir  (t_rvbap *x, double spreaddir[3],
                              double vscartdir[3], double spread_base[3]);
static void new_spread_base (t_rvbap *x, double spreaddir[3],
                              double vscartdir[3]);

/* =========================================================================
 * ext_main — called by Max when the external is loaded
 * ========================================================================= */
void ext_main(void *r)
{
    t_class *c = class_new("rvbap",
                           (method)rvbap_new,
                           (method)rvbap_free,
                           sizeof(t_rvbap),
                           NULL,
                           A_GIMME, 0);

    class_addmethod(c, (method)rvbap_bang,   "bang",                 0);
    class_addmethod(c, (method)rvbap_int,    "int",    A_LONG,       0);
    class_addmethod(c, (method)rvbap_float,  "float",  A_FLOAT,      0);
    class_addmethod(c, (method)rvbap_matrix, "loudspeaker-matrices", A_GIMME, 0);
    class_addmethod(c, (method)rvbap_assist, "assist", A_CANT,       0);

    class_register(CLASS_BOX, c);
    rvbap_class = c;

    object_post(NULL, "rvbap v1.2 — Max 9 / 64-bit ARM port");
    object_post(NULL, "Algorithm: Ville Pulkki; reverb: Olaf Matthes");
}

/* =========================================================================
 * rvbap_new — object constructor
 * ========================================================================= */
static void *rvbap_new(t_symbol *s, long ac, t_atom *av)
{
    t_rvbap *x = (t_rvbap *)object_alloc(rvbap_class);
    if (!x) return NULL;

    /* --- proxy inlets (right-to-left, so inlet 4 first) --- */
    x->x_proxy[3] = proxy_new((t_object *)x, 4, &x->x_inlet); /* distance  */
    x->x_proxy[2] = proxy_new((t_object *)x, 3, &x->x_inlet); /* spread    */
    x->x_proxy[1] = proxy_new((t_object *)x, 2, &x->x_inlet); /* elevation */
    x->x_proxy[0] = proxy_new((t_object *)x, 1, &x->x_inlet); /* azimuth   */

    /* --- outlets (right-to-left) --- */
    x->x_outlet4 = floatout((t_object *)x);  /* distance  */
    x->x_outlet3 = floatout((t_object *)x);  /* spread    */
    x->x_outlet2 = floatout((t_object *)x);  /* elevation */
    x->x_outlet1 = floatout((t_object *)x);  /* azimuth   */
    x->x_outlet0 = listout ((t_object *)x);  /* gains     */

    /* --- defaults --- */
    x->x_azi              = 0;
    x->x_ele              = 0;
    x->x_dist             = 1.0;
    x->x_spread           = 0;
    x->x_spread_base[0]   = 0.0;
    x->x_spread_base[1]   = 1.0;
    x->x_spread_base[2]   = 0.0;
    x->x_lsset_available  = 0;

    /* --- optional creation arguments: azi, ele, dist --- */
    if (ac > 0) {
        if (atom_gettype(av) == A_LONG)
            x->x_azi = atom_getlong(av);
        else if (atom_gettype(av) == A_FLOAT)
            x->x_azi = (t_atom_long)atom_getfloat(av);
    }
    if (ac > 1) {
        if (atom_gettype(av+1) == A_LONG)
            x->x_ele = atom_getlong(av+1);
        else if (atom_gettype(av+1) == A_FLOAT)
            x->x_ele = (t_atom_long)atom_getfloat(av+1);
    }
    if (ac > 2) {
        if (atom_gettype(av+2) == A_LONG)
            x->x_dist = (double)atom_getlong(av+2);
        else if (atom_gettype(av+2) == A_FLOAT)
            x->x_dist = (double)atom_getfloat(av+2);
    }

    return x;
}

/* =========================================================================
 * rvbap_free — object destructor
 * ========================================================================= */
static void rvbap_free(t_rvbap *x)
{
    for (int i = 0; i < 4; i++) {
        if (x->x_proxy[i])
            object_free(x->x_proxy[i]);
    }
}

/* =========================================================================
 * rvbap_assist — inlet/outlet tooltip strings
 * ========================================================================= */
static void rvbap_assist(t_rvbap *x, void *b, long m, long a, char *s)
{
    if (m == ASSIST_INLET) {
        switch (a) {
            case 0: snprintf(s, 256, "loudspeaker-matrices / Bang to output gains"); break;
            case 1: snprintf(s, 256, "(int/float) azimuth");    break;
            case 2: snprintf(s, 256, "(int/float) elevation");  break;
            case 3: snprintf(s, 256, "(int/float) spreading");  break;
            case 4: snprintf(s, 256, "(float) distance");       break;
        }
    } else {  /* ASSIST_OUTLET */
        switch (a) {
            case 0: snprintf(s, 256, "(list) matrix~ values");   break;
            case 1: snprintf(s, 256, "(float) actual azimuth");  break;
            case 2: snprintf(s, 256, "(float) actual elevation");break;
            case 3: snprintf(s, 256, "(float) actual spreading");break;
            case 4: snprintf(s, 256, "(float) actual distance"); break;
        }
    }
}

/* =========================================================================
 * rvbap_int / rvbap_float — inlet handlers
 * Use proxy_getinlet() to know which inlet fired.
 * ========================================================================= */
static void rvbap_int(t_rvbap *x, t_atom_long n)
{
    long inlet = proxy_getinlet((t_object *)x);
    switch (inlet) {
        case 1:
            x->x_azi = n;
            break;
        case 2:
            x->x_ele = n;
            break;
        case 3:
            if (n < 0)   n = 0;
            if (n > 100) n = 100;
            x->x_spread = n;
            break;
        case 4:
            if (n < 1) n = 1;
            x->x_dist = (double)n;
            break;
    }
}

static void rvbap_float(t_rvbap *x, double n)
{
    long inlet = proxy_getinlet((t_object *)x);
    switch (inlet) {
        case 1:
            x->x_azi = (t_atom_long)n;
            break;
        case 2:
            x->x_ele = (t_atom_long)n;
            break;
        case 3:
            if (n < 0.0)   n = 0.0;
            if (n > 100.0) n = 100.0;
            x->x_spread = (t_atom_long)n;
            break;
        case 4:
            if (n < 1.0) n = 1.0;
            x->x_dist = n;
            break;
    }
}

/* =========================================================================
 * Geometry helpers
 * ========================================================================= */

static void angle_to_cart(t_atom_long azi, t_atom_long ele, double res[3])
/* converts angular coordinates (degrees) to unit Cartesian vector */
{
    double atorad = 2.0 * M_PI / 360.0;
    res[0] = cos((double)azi * atorad) * cos((double)ele * atorad);
    res[1] = sin((double)azi * atorad) * cos((double)ele * atorad);
    res[2] = sin((double)ele * atorad);
}

static void cart_to_angle(double cvec[3], double avec[3])
/* converts Cartesian vector to angular coordinates + distance */
{
    double atorad = 2.0 * M_PI / 360.0;
    double dist, atan_y_per_x, atan_x_pl_y_per_z;
    double azi, ele;

    if (cvec[0] == 0.0)
        atan_y_per_x = M_PI / 2.0;
    else
        atan_y_per_x = atan(cvec[1] / cvec[0]);

    azi = atan_y_per_x / atorad;
    if (cvec[0] < 0.0)
        azi += 180.0;

    dist = sqrt(cvec[0]*cvec[0] + cvec[1]*cvec[1]);

    if (cvec[2] == 0.0)
        atan_x_pl_y_per_z = 0.0;
    else
        atan_x_pl_y_per_z = atan(cvec[2] / dist);

    if (dist == 0.0)
        atan_x_pl_y_per_z = (cvec[2] < 0.0) ? -M_PI/2.0 : M_PI/2.0;

    ele  = atan_x_pl_y_per_z / atorad;
    dist = sqrt(cvec[0]*cvec[0] + cvec[1]*cvec[1] + cvec[2]*cvec[2]);

    avec[0] = azi;
    avec[1] = ele;
    avec[2] = dist;
}

static void cross_prod(double v1[3], double v2[3], double v3[3])
/* normalised vector cross product */
{
    double length;
    v3[0] = (v1[1]*v2[2]) - (v1[2]*v2[1]);
    v3[1] = (v1[2]*v2[0]) - (v1[0]*v2[2]);
    v3[2] = (v1[0]*v2[1]) - (v1[1]*v2[0]);
    length = sqrt(v3[0]*v3[0] + v3[1]*v3[1] + v3[2]*v3[2]);
    v3[0] /= length;
    v3[1] /= length;
    v3[2] /= length;
}

/* =========================================================================
 * vbap — core gain calculation
 * ========================================================================= */
static void vbap(double g[3], t_atom_long ls[3], t_rvbap *x)
{
    int i, j, k, gains_modified;
    double small_g, big_sm_g, gtmp[3];
    long winner_set = 0;
    double cartdir[3], new_cartdir[3], new_angle_dir[3];
    long dim = (long)x->x_dimension;
    long neg_g_am, best_neg_g_am;
    double power;

    /* normalise azimuth to [-179 … 180] */
    while (x->x_azi >  180) x->x_azi -= 360;
    while (x->x_azi < -179) x->x_azi += 360;

    /* normalise elevation, or force to 0 in 2-D */
    if (dim == 3) {
        while (x->x_ele >  180) x->x_ele -= 360;
        while (x->x_ele < -179) x->x_ele += 360;
    } else {
        x->x_ele = 0;
    }

    angle_to_cart(x->x_azi, x->x_ele, cartdir);
    big_sm_g     = -100000.0;
    best_neg_g_am = 3;

    for (i = 0; i < x->x_lsset_amount; i++) {
        small_g  = 10000000.0;
        neg_g_am = 3;
        for (j = 0; j < dim; j++) {
            gtmp[j] = 0.0;
            for (k = 0; k < dim; k++)
                gtmp[j] += cartdir[k] * x->x_set_inv_matx[i][k + j*dim];
            if (gtmp[j] < small_g)   small_g = gtmp[j];
            if (gtmp[j] >= -0.01)    neg_g_am--;
        }
        if (small_g > big_sm_g && neg_g_am <= best_neg_g_am) {
            big_sm_g      = small_g;
            best_neg_g_am = neg_g_am;
            winner_set    = i;
            g[0]  = gtmp[0];          g[1]  = gtmp[1];
            ls[0] = x->x_lsset[i][0]; ls[1] = x->x_lsset[i][1];
            if (dim == 3) {
                g[2]  = gtmp[2];
                ls[2] = x->x_lsset[i][2];
            } else {
                g[2]  = 0.0;
                ls[2] = 0;
            }
        }
    }

    /* if a negative gain was produced, clamp and recalculate direction */
    if (dim == 3) {
        gains_modified = 0;
        for (i = 0; i < dim; i++)
            if (g[i] < -0.01) { g[i] = 0.0001; gains_modified = 1; }

        if (gains_modified) {
            new_cartdir[0] = x->x_set_matx[winner_set][0]*g[0]
                           + x->x_set_matx[winner_set][1]*g[1]
                           + x->x_set_matx[winner_set][2]*g[2];
            new_cartdir[1] = x->x_set_matx[winner_set][3]*g[0]
                           + x->x_set_matx[winner_set][4]*g[1]
                           + x->x_set_matx[winner_set][5]*g[2];
            new_cartdir[2] = x->x_set_matx[winner_set][6]*g[0]
                           + x->x_set_matx[winner_set][7]*g[1]
                           + x->x_set_matx[winner_set][8]*g[2];
            cart_to_angle(new_cartdir, new_angle_dir);
            x->x_azi = (t_atom_long)(new_angle_dir[0] + 0.5);
            x->x_ele = (t_atom_long)(new_angle_dir[1] + 0.5);
        }
    }

    power = sqrt(g[0]*g[0] + g[1]*g[1] + g[2]*g[2]);
    g[0] /= power;
    g[1] /= power;
    g[2] /= power;
}

/* =========================================================================
 * additive_vbap — accumulate gains for spreading
 * ========================================================================= */
static void additive_vbap(double *final_gs, double cartdir[3], t_rvbap *x)
{
    int i, j, k, gains_modified;
    double small_g, big_sm_g, gtmp[3];
    long winner_set = 0;
    long dim = (long)x->x_dimension;
    long neg_g_am, best_neg_g_am;
    double g[3], power;
    t_atom_long ls[3] = {0, 0, 0};

    big_sm_g      = -100000.0;
    best_neg_g_am = 3;

    for (i = 0; i < x->x_lsset_amount; i++) {
        small_g  = 10000000.0;
        neg_g_am = 3;
        for (j = 0; j < dim; j++) {
            gtmp[j] = 0.0;
            for (k = 0; k < dim; k++)
                gtmp[j] += cartdir[k] * x->x_set_inv_matx[i][k + j*dim];
            if (gtmp[j] < small_g)  small_g = gtmp[j];
            if (gtmp[j] >= -0.01)   neg_g_am--;
        }
        if (small_g > big_sm_g && neg_g_am <= best_neg_g_am) {
            big_sm_g      = small_g;
            best_neg_g_am = neg_g_am;
            winner_set    = i;
            g[0]  = gtmp[0];          g[1]  = gtmp[1];
            ls[0] = x->x_lsset[i][0]; ls[1] = x->x_lsset[i][1];
            if (dim == 3) {
                g[2]  = gtmp[2];
                ls[2] = x->x_lsset[i][2];
            } else {
                g[2]  = 0.0;
                ls[2] = 0;
            }
        }
    }

    gains_modified = 0;
    for (i = 0; i < dim; i++)
        if (g[i] < -0.01) gains_modified = 1;

    if (!gains_modified) {
        power = (dim == 3)
            ? sqrt(g[0]*g[0] + g[1]*g[1] + g[2]*g[2])
            : sqrt(g[0]*g[0] + g[1]*g[1]);
        g[0] /= power;
        g[1] /= power;
        if (dim == 3) g[2] /= power;

        final_gs[ls[0]-1] += g[0];
        final_gs[ls[1]-1] += g[1];
        if (dim == 3)
            final_gs[ls[2]-1] += g[2];
    }
}

/* =========================================================================
 * Spreading helpers
 * ========================================================================= */
static void new_spread_dir(t_rvbap *x, double spreaddir[3],
                            double vscartdir[3], double spread_base[3])
{
    double beta, m_gamma, a, b, power;

    m_gamma = acos(vscartdir[0]*spread_base[0]
                 + vscartdir[1]*spread_base[1]
                 + vscartdir[2]*spread_base[2]) / M_PI * 180.0;

    if (fabs(m_gamma) < 1.0) {
        angle_to_cart(x->x_azi + 90, 0, spread_base);
        m_gamma = acos(vscartdir[0]*spread_base[0]
                     + vscartdir[1]*spread_base[1]
                     + vscartdir[2]*spread_base[2]) / M_PI * 180.0;
    }

    beta = 180.0 - m_gamma;
    b    = sin(x->x_spread * M_PI / 180.0) / sin(beta * M_PI / 180.0);
    a    = sin((180.0 - x->x_spread - beta) * M_PI / 180.0)
         / sin(beta * M_PI / 180.0);

    spreaddir[0] = a*vscartdir[0] + b*spread_base[0];
    spreaddir[1] = a*vscartdir[1] + b*spread_base[1];
    spreaddir[2] = a*vscartdir[2] + b*spread_base[2];

    power = sqrt(spreaddir[0]*spreaddir[0]
               + spreaddir[1]*spreaddir[1]
               + spreaddir[2]*spreaddir[2]);
    spreaddir[0] /= power;
    spreaddir[1] /= power;
    spreaddir[2] /= power;
}

static void new_spread_base(t_rvbap *x, double spreaddir[3],
                             double vscartdir[3])
{
    double d, power;

    d = cos((double)x->x_spread / 180.0 * M_PI);
    x->x_spread_base[0] = spreaddir[0] - d*vscartdir[0];
    x->x_spread_base[1] = spreaddir[1] - d*vscartdir[1];
    x->x_spread_base[2] = spreaddir[2] - d*vscartdir[2];

    power = sqrt(x->x_spread_base[0]*x->x_spread_base[0]
               + x->x_spread_base[1]*x->x_spread_base[1]
               + x->x_spread_base[2]*x->x_spread_base[2]);
    x->x_spread_base[0] /= power;
    x->x_spread_base[1] /= power;
    x->x_spread_base[2] /= power;
}

/* =========================================================================
 * spread_it — apply source spreading
 * See: V. Pulkki "Uniform spreading of amplitude panned virtual sources",
 *      WASPAA 1999
 * ========================================================================= */
static void spread_it(t_rvbap *x, double *final_gs)
{
    double  vscartdir[3];
    double  spreaddir[16][3];
    double  spreadbase[16][3];
    long    i, spreaddirnum;
    double  power;

    if (x->x_dimension == 3) {
        spreaddirnum = 16;
        angle_to_cart(x->x_azi, x->x_ele, vscartdir);
        new_spread_dir(x, spreaddir[0], vscartdir, x->x_spread_base);
        new_spread_base(x, spreaddir[0], vscartdir);

        cross_prod(x->x_spread_base, vscartdir, spreadbase[1]);
        cross_prod(spreadbase[1],    vscartdir, spreadbase[2]);
        cross_prod(spreadbase[2],    vscartdir, spreadbase[3]);

        for (i=0;i<3;i++) spreadbase[4][i]  = (x->x_spread_base[i] + spreadbase[1][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[5][i]  = (spreadbase[1][i] + spreadbase[2][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[6][i]  = (spreadbase[2][i] + spreadbase[3][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[7][i]  = (spreadbase[3][i] + x->x_spread_base[i]) / 2.0;

        for (i=0;i<3;i++) spreadbase[8][i]  = (vscartdir[i] + x->x_spread_base[i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[9][i]  = (vscartdir[i] + spreadbase[1][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[10][i] = (vscartdir[i] + spreadbase[2][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[11][i] = (vscartdir[i] + spreadbase[3][i]) / 2.0;

        for (i=0;i<3;i++) spreadbase[12][i] = (vscartdir[i] + spreadbase[8][i])  / 2.0;
        for (i=0;i<3;i++) spreadbase[13][i] = (vscartdir[i] + spreadbase[9][i])  / 2.0;
        for (i=0;i<3;i++) spreadbase[14][i] = (vscartdir[i] + spreadbase[10][i]) / 2.0;
        for (i=0;i<3;i++) spreadbase[15][i] = (vscartdir[i] + spreadbase[11][i]) / 2.0;

        additive_vbap(final_gs, spreaddir[0], x);
        for (i = 1; i < spreaddirnum; i++) {
            new_spread_dir(x, spreaddir[i], vscartdir, spreadbase[i]);
            additive_vbap(final_gs, spreaddir[i], x);
        }

    } else if (x->x_dimension == 2) {
        spreaddirnum = 6;
        angle_to_cart(x->x_azi - x->x_spread,     0, spreaddir[0]);
        angle_to_cart(x->x_azi - x->x_spread/2,   0, spreaddir[1]);
        angle_to_cart(x->x_azi - x->x_spread/4,   0, spreaddir[2]);
        angle_to_cart(x->x_azi + x->x_spread/4,   0, spreaddir[3]);
        angle_to_cart(x->x_azi + x->x_spread/2,   0, spreaddir[4]);
        angle_to_cart(x->x_azi + x->x_spread,     0, spreaddir[5]);
        for (i = 0; i < spreaddirnum; i++)
            additive_vbap(final_gs, spreaddir[i], x);
    } else {
        return;
    }

    if (x->x_spread > 70) {
        double extra = (x->x_spread - 70.0) / 30.0;
        extra = extra * extra * 10.0;
        for (i = 0; i < x->x_ls_amount; i++)
            final_gs[i] += extra;
    }

    for (i = 0, power = 0.0; i < x->x_ls_amount; i++)
        power += final_gs[i] * final_gs[i];
    power = sqrt(power);
    for (i = 0; i < x->x_ls_amount; i++)
        final_gs[i] /= power;
}

/* =========================================================================
 * equal_reverb — compute static equalised reverb gains
 * ========================================================================= */
static void equal_reverb(t_rvbap *x, double *final_gs)
{
    double spreaddir[16][3];
    long   i, spreaddirnum;
    double power;

    if (x->x_dimension == 3) {
        spreaddirnum = 5;
        angle_to_cart( 90,  0, spreaddir[0]);
        angle_to_cart(180,  0, spreaddir[1]);
        angle_to_cart(270,  0, spreaddir[2]);
        angle_to_cart(  0, 90, spreaddir[3]);
        angle_to_cart(  0,-90, spreaddir[4]);
        for (i = 1; i < spreaddirnum; i++)
            additive_vbap(x->x_reverb_gs, spreaddir[i], x);

    } else if (x->x_dimension == 2) {
        spreaddirnum = 7;
        angle_to_cart( 90, 0, spreaddir[0]);
        angle_to_cart(180, 0, spreaddir[1]);
        angle_to_cart(270, 0, spreaddir[2]);
        angle_to_cart( 45, 0, spreaddir[3]);
        angle_to_cart(135, 0, spreaddir[4]);
        angle_to_cart(225, 0, spreaddir[5]);
        angle_to_cart(315, 0, spreaddir[6]);
        for (i = 0; i < spreaddirnum; i++)
            additive_vbap(x->x_reverb_gs, spreaddir[i], x);
    } else {
        return;
    }

    for (i = 0, power = 0.0; i < x->x_ls_amount; i++)
        power += x->x_reverb_gs[i] * x->x_reverb_gs[i];
    power = sqrt(power);
    for (i = 0; i < x->x_ls_amount; i++)
        final_gs[i] /= power;
}

/* =========================================================================
 * rvbap_bang — top-level: calculate and output gains
 * ========================================================================= */
static void rvbap_bang(t_rvbap *x)
{
    t_atom  at[MAX_LS_AMOUNT];
    double  g[3];
    t_atom_long ls[3];
    long    i;
    double  overdist, oversqrtdist;
    double *final_gs;

    if (!x->x_lsset_available) {
        object_error((t_object *)x, "rvbap: configure loudspeakers first!");
        return;
    }

    /* garde-fou : ls_amount doit être dans les limites */
    if (x->x_ls_amount <= 0 || x->x_ls_amount > MAX_LS_AMOUNT) {
        object_error((t_object *)x, "rvbap: invalid ls_amount (%ld)", x->x_ls_amount);
        return;
    }

    /* utiliser sysmem_newptrclear pour garantir la mise à zéro */
    final_gs = (double *)sysmem_newptrclear(x->x_ls_amount * sizeof(double));
    if (!final_gs) {
        object_error((t_object *)x, "rvbap: out of memory");
        return;
    }

    vbap(g, ls, x);

    /* sécurisation des indices ls[] avant d'écrire dans final_gs */
    for (i = 0; i < x->x_dimension; i++) {
        if (ls[i] >= 1 && ls[i] <= x->x_ls_amount)
            final_gs[ls[i]-1] = g[i];
    }

    if (x->x_spread != 0)
        spread_it(x, final_gs);

    overdist     = 1.0 / x->x_dist;
    oversqrtdist = 1.0 / sqrt(x->x_dist);

    for (i = 0; i < x->x_ls_amount; i++) {
        /* gain direct */
        atom_setlong (&at[0], (t_atom_long)i);
        atom_setfloat(&at[1], final_gs[i] * overdist);
        outlet_list(x->x_outlet0, NULL, 2, at);

        /* gain réverbéré */
        atom_setlong (&at[0], (t_atom_long)(i + x->x_ls_amount));
        atom_setfloat(&at[1], (oversqrtdist * overdist * x->x_reverb_gs[i])
                             + (oversqrtdist * (1.0 - overdist) * final_gs[i]));
        outlet_list(x->x_outlet0, NULL, 2, at);
    }

    outlet_float(x->x_outlet1, (double)x->x_azi);
    outlet_float(x->x_outlet2, (double)x->x_ele);
    outlet_float(x->x_outlet3, (double)x->x_spread);
    outlet_float(x->x_outlet4, x->x_dist);

    sysmem_freeptr(final_gs);
}

/* =========================================================================
 * rvbap_matrix — receive and store loudspeaker matrices,
 *                then pre-compute equal-reverb gains
 * ========================================================================= */
static void rvbap_matrix(t_rvbap *x, t_symbol *s, long ac, t_atom *av)
{
    long dp = 0;   /* data pointer into av[] */
    long sp = 0;   /* set pointer            */
    long i, counter;
    t_atom_long azi_save = x->x_azi, ele_save = x->x_ele;
    double g[3];
    t_atom_long ls[3];

    if (ac < 1) return;

    /* first atom: dimension (2 or 3) */
    if (atom_gettype(av+dp) == A_FLOAT || atom_gettype(av+dp) == A_LONG) {
        x->x_dimension = (t_atom_long)atom_getlong(av+dp++);
        x->x_lsset_available = 1;
    } else {
        object_error((t_object *)x, "rvbap: error in loudspeaker data (dimension)");
        x->x_lsset_available = 0;
        return;
    }

    /* second atom: loudspeaker count */
    if (ac < 2 || (atom_gettype(av+dp) != A_FLOAT && atom_gettype(av+dp) != A_LONG)) {
        object_error((t_object *)x, "rvbap: error in loudspeaker data (ls count)");
        x->x_lsset_available = 0;
        return;
    }
    x->x_ls_amount = (t_atom_long)atom_getlong(av+dp++);

    /* calculate how many sets are encoded */
    if (x->x_dimension == 3)
        counter = (ac - 2) / (x->x_dimension*x->x_dimension*2 + x->x_dimension);
    else
        counter = (ac - 2) / (x->x_dimension*x->x_dimension   + x->x_dimension);

    if (counter <= 0) {
        object_error((t_object *)x, "rvbap: error in loudspeaker data (no sets found)");
        x->x_lsset_available = 0;
        return;
    }
    x->x_lsset_amount = counter;

    while (counter-- > 0) {
        /* channel numbers for this set */
        for (i = 0; i < x->x_dimension; i++) {
            if (atom_gettype(av+dp) == A_FLOAT || atom_gettype(av+dp) == A_LONG) {
                x->x_lsset[sp][i] = (t_atom_long)atom_getlong(av+dp++);
            } else {
                object_error((t_object *)x, "rvbap: error in loudspeaker data (channel)");
                x->x_lsset_available = 0;
                return;
            }
        }
        /* inverse matrix */
        for (i = 0; i < x->x_dimension * x->x_dimension; i++) {
            if (atom_gettype(av+dp) == A_FLOAT || atom_gettype(av+dp) == A_LONG) {
                x->x_set_inv_matx[sp][i] = (double)atom_getfloat(av+dp++);
            } else {
                object_error((t_object *)x, "rvbap: error in loudspeaker data (inv matrix)");
                x->x_lsset_available = 0;
                return;
            }
        }
        /* forward matrix (3-D only) */
        if (x->x_dimension == 3) {
            for (i = 0; i < x->x_dimension * x->x_dimension; i++) {
                if (atom_gettype(av+dp) == A_FLOAT || atom_gettype(av+dp) == A_LONG) {
                    x->x_set_matx[sp][i] = (double)atom_getfloat(av+dp++);
                } else {
                    object_error((t_object *)x, "rvbap: error in loudspeaker data (fwd matrix)");
                    x->x_lsset_available = 0;
                    return;
                }
            }
        }
        sp++;
    }

    /* --- pre-compute static equal-reverb correction gains --- */
    x->x_azi = 0;
    x->x_ele = 0;
    vbap(g, ls, x);

    for (i = 0; i < x->x_ls_amount; i++)
        x->x_reverb_gs[i] = 0.0;
    for (i = 0; i < x->x_dimension; i++)
        x->x_reverb_gs[ls[i]-1] = g[i];

    equal_reverb(x, x->x_reverb_gs);

    object_post((t_object *)x, "rvbap: loudspeaker setup configured (%ld sets, %ld speakers)",
                x->x_lsset_amount, x->x_ls_amount);

    /* restore user's panning directions */
    x->x_azi = azi_save;
    x->x_ele = ele_save;
}
