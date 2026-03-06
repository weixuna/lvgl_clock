#include "App.h"
#include "lvgl/lvgl.h"
#include <math.h>
#include <time.h>
#include <stdio.h>
#include <string.h>


#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#define PI_F     ((float) M_PI)
#define TWO_PI_F (2.0f * PI_F)

/* 白（时）/ 荧光绿（分）/ 赛博橙（秒） */
#define COLOR_HOUR lv_color_make(0xFF, 0xFF, 0xFF)
#define COLOR_MIN  lv_color_make(0xB4, 0xFF, 0x29)
#define COLOR_SEC  lv_color_make(0xFF, 0x5E, 0x00)
#define COLOR_BG   lv_color_make(0x03, 0x03, 0x03)

/* 动画速度（线性，约 0.67s 完成过渡） */
#define ANIM_SPEED 1.5f


static int s_locked = 0;
static float s_t_raw = 0.0f;
static float s_t = 0.0f;

static lv_obj_t *s_watch_obj = NULL;
static lv_timer_t *s_anim_timer = NULL;
static uint32_t s_last_ms = 0;


static uint32_t s_sec_tick_ref = 0;
static int s_last_tm_sec = -1;


/**
 * @brief float 坐标画直线
 */
static void draw_line_f(
    lv_draw_ctx_t *draw_ctx, float x1, float y1, float x2, float y2, lv_color_t color, lv_coord_t width, lv_opa_t opa)
{
    if (opa < 2)
        return;

    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = color;
    dsc.width = width;
    dsc.round_start = 1;
    dsc.round_end = 1;
    dsc.opa = opa;

    lv_point_t p1 = {(lv_coord_t) roundf(x1), (lv_coord_t) roundf(y1)};
    lv_point_t p2 = {(lv_coord_t) roundf(x2), (lv_coord_t) roundf(y2)};
    lv_draw_line(draw_ctx, &dsc, &p1, &p2);
}

/**
 * @brief 画实心圆点
 */
static void draw_dot_f(lv_draw_ctx_t *draw_ctx, float cx, float cy, float r, lv_color_t color, lv_opa_t opa)
{
    if (opa < 2)
        return;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = color;
    dsc.bg_opa = opa;
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.border_width = 0;

    lv_coord_t ir = (lv_coord_t) roundf(r);
    lv_area_t area;
    area.x1 = (lv_coord_t) roundf(cx) - ir;
    area.y1 = (lv_coord_t) roundf(cy) - ir;
    area.x2 = (lv_coord_t) roundf(cx) + ir;
    area.y2 = (lv_coord_t) roundf(cy) + ir;
    lv_draw_rect(draw_ctx, &dsc, &area);
}

/**
 * @brief 左对齐文字，返回文字右边缘 X 坐标（用于逐字符横排）
 *
 * @param ty_mid  文字垂直中心 Y（textBaseline = 'middle' 语义）
 * @return        下一个字符起始 X
 */
static float draw_label_left(lv_draw_ctx_t *draw_ctx,
                             float tx,
                             float ty_mid,
                             const char *text,
                             lv_color_t color,
                             const lv_font_t *font,
                             lv_opa_t opa)
{
    if (opa < 2)
        return tx;

    lv_coord_t tw = lv_txt_get_width(text, (uint32_t) strlen(text), font, 0, LV_TEXT_FLAG_NONE);
    lv_coord_t th = (lv_coord_t) font->line_height;

    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.color = color;
    dsc.font = font;
    dsc.align = LV_TEXT_ALIGN_LEFT;
    dsc.opa = opa;

    lv_area_t area;
    area.x1 = (lv_coord_t) roundf(tx);
    area.y1 = (lv_coord_t) roundf(ty_mid - (float) th / 2.0f);
    area.x2 = (lv_coord_t) roundf(tx + (float) tw + 2.0f);
    area.y2 = (lv_coord_t) roundf(ty_mid + (float) th / 2.0f);
    lv_draw_label(draw_ctx, &dsc, &area, text, NULL);

    return tx + (float) tw;
}

/**
 * @brief 居中文字（用于刻度数字）
 */
static void draw_label_center(lv_draw_ctx_t *draw_ctx,
                              float tx,
                              float ty,
                              const char *text,
                              lv_color_t color,
                              const lv_font_t *font,
                              lv_opa_t opa,
                              lv_coord_t area_w)
{
    if (opa < 2)
        return;

    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.color = color;
    dsc.font = font;
    dsc.align = LV_TEXT_ALIGN_CENTER;
    dsc.opa = opa;

    lv_coord_t th = (lv_coord_t) font->line_height;
    lv_area_t area;
    area.x1 = (lv_coord_t) roundf(tx - (float) area_w / 2.0f);
    area.y1 = (lv_coord_t) roundf(ty - (float) th / 2.0f);
    area.x2 = (lv_coord_t) roundf(tx + (float) area_w / 2.0f);
    area.y2 = (lv_coord_t) roundf(ty + (float) th / 2.0f);
    lv_draw_label(draw_ctx, &dsc, &area, text, NULL);
}

/*********************
 *  极光锁定表盘绘制
 *********************/

/**
 * @brief 缓动函数：easeInOutCubic
 */
static float ease_in_out_cubic(float x)
{
    if (x < 0.5f)
        return 4.0f * x * x * x;
    float f = -2.0f * x + 2.0f;
    return 1.0f - f * f * f / 2.0f;
}

/**
 * @brief 聚光灯透明度（锁定时将远离3点方向的刻度暗化）
 *
 * @param global_a  刻度在屏幕空间的实际角度（弧度）
 * @param t         动画进度 [0,1]
 */
static lv_opa_t spotlight_opa(float global_a, float t)
{
    if (t < 0.01f)
        return LV_OPA_COVER;

    /* 计算与0度（3点方向）的角度距离，映射到 [0, PI] */
    float na = fmodf(global_a, TWO_PI_F);
    if (na < 0.0f)
        na += TWO_PI_F;
    if (na > PI_F)
        na = TWO_PI_F - na; /* 折叠到 [0, PI] */

    float falloff = fmaxf(0.0f, 1.0f - na / (PI_F / 3.0f));
    float focus_opa = 1.0f * (1.0f - t) + (0.15f + 0.85f * falloff) * t;
    return (lv_opa_t) (focus_opa * (float) LV_OPA_COVER);
}

/**
 * @brief 绘制单层拨盘（60刻度 + 主刻度数字 + 指针）
 *
 * @param wcx, wcy   世界原点（摄像机变换后的屏幕坐标）
 * @param R          该层有效半径（已含 cam_scale）
 * @param max_val    满圈单位（12/60）
 * @param V_cur      当前连续时间值
 * @param color      该层颜色
 * @param t          动画进度 [0,1]
 * @param is_hour    是否是小时盘（影响字号与刻度标号）
 * @param hand_w     指针线宽
 */
static void draw_dial_layer(lv_draw_ctx_t *draw_ctx,
                            float wcx,
                            float wcy,
                            float R,
                            float max_val,
                            float V_cur,
                            lv_color_t color,
                            float t,
                            int is_hour,
                            lv_coord_t hand_w)
{
    /* 指针自然角度（以正右方0度为基准，12点 = -PI/2） */
    float native_V_ang = (V_cur / max_val) * TWO_PI_F - PI_F / 2.0f;

    /* 锁定旋转量：把指针转到3点方向（0度） */
    float D_rot = (-native_V_ang) * t;

    /* 指针绘制角度：t=0时指针在自然位，t=1时指向0度 */
    float hand_ang = native_V_ang * (1.0f - t);

    /* 60个刻度 */
    for (int i = 0; i < 60; i++)
    {
        int is_major = (i % 5 == 0);
        float native_a = (float) i / 60.0f * TWO_PI_F - PI_F / 2.0f;
        float global_a = native_a + D_rot;

        lv_opa_t tick_opa = spotlight_opa(global_a, t);

        float tick_l = is_major ? 10.0f : 4.0f;
        lv_coord_t tick_w = is_major ? 2 : 1;

        float p1x = wcx + R * cosf(global_a);
        float p1y = wcy + R * sinf(global_a);
        float p2x = wcx + (R - tick_l) * cosf(global_a);
        float p2y = wcy + (R - tick_l) * sinf(global_a);
        draw_line_f(draw_ctx, p1x, p1y, p2x, p2y, color, tick_w, tick_opa);

        /* 主刻度数字（始终保持屏幕直立） */
        if (is_major)
        {
            float text_dist = 24.0f + 10.0f * t;
            float tx = wcx + (R - tick_l - text_dist) * cosf(global_a);
            float ty = wcy + (R - tick_l - text_dist) * sinf(global_a);

            char buf[8];
            if (is_hour)
            {
                int val = i / 5;
                if (val == 0)
                    val = 12;
                snprintf(buf, sizeof(buf), "%d", val);
            }
            else
            {
                snprintf(buf, sizeof(buf), "%02d", i);
            }

            const lv_font_t *f = is_hour ? &lv_font_montserrat_16 : &lv_font_montserrat_14;
            draw_label_center(draw_ctx, tx, ty, buf, color, f, tick_opa, is_hour ? 24 : 22);
        }
    }

    /* 指针：从中心到对应角度 */
    float hx = wcx + R * cosf(hand_ang);
    float hy = wcy + R * sinf(hand_ang);
    draw_line_f(draw_ctx, wcx, wcy, hx, hy, color, hand_w, LV_OPA_COVER);
}

/*********************
 *  USER CODE START
 *********************/

/**
 * @brief 自定义绘制回调
 */
static void draw_watch_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);

    lv_area_t obj_area;
    lv_obj_get_coords(obj, &obj_area);

    float scr_cx = (obj_area.x1 + obj_area.x2) / 2.0f;
    float scr_cy = (obj_area.y1 + obj_area.y2) / 2.0f;
    float w = (float) lv_area_get_width(&obj_area);
    float h = (float) lv_area_get_height(&obj_area);
    float min_dim = (w < h) ? w : h;

    float anim_t = s_t;

    /* 基础三环半径 */
    float R_h = min_dim * 0.16f;
    float R_m = min_dim * 0.28f;
    float R_s = min_dim * 0.40f;

    /* 摄像机变换：放大 + 向左平移，腾出右侧给HUD
     *   screen_pos = scr_center + cam_scale * (cam_x_world + world_pos) */
    float cam_scale = 1.0f + 0.45f * anim_t;
    float cam_x_w = -(R_m * 1.3f) * anim_t; /* 世界坐标平移量 */

    float wcx = scr_cx + cam_scale * cam_x_w; /* 实际绘制原点 X */
    float wcy = scr_cy;

    /* 有效半径（含摄像机缩放） */
    float R_h_s = R_h * cam_scale;
    float R_m_s = R_m * cam_scale;
    float R_s_s = R_s * cam_scale;

    /* 获取系统时间（毫秒级平滑） */
    time_t now_t = time(NULL);
    struct tm *now = localtime(&now_t);

    if (now->tm_sec != s_last_tm_sec)
    {
        s_sec_tick_ref = lv_tick_get();
        s_last_tm_sec = now->tm_sec;
    }
    float ms_frac = (float) (lv_tick_get() - s_sec_tick_ref) / 1000.0f;
    if (ms_frac < 0.0f)
        ms_frac = 0.0f;
    if (ms_frac > 1.0f)
        ms_frac = 1.0f;

    float V_sec = (float) now->tm_sec + ms_frac;
    float V_min = (float) now->tm_min + V_sec / 60.0f;
    float V_hour = (float) (now->tm_hour % 12) + V_min / 60.0f;

    /*  三层拨盘（时 / 分 / 秒）  */
    draw_dial_layer(draw_ctx, wcx, wcy, R_h_s, 12.0f, V_hour, COLOR_HOUR, anim_t, 1, 6);
    draw_dial_layer(draw_ctx, wcx, wcy, R_m_s, 60.0f, V_min, COLOR_MIN, anim_t, 0, 4);
    draw_dial_layer(draw_ctx, wcx, wcy, R_s_s, 60.0f, V_sec, COLOR_SEC, anim_t, 0, 2);

    /*  HUD 面板（随 t 渐现）  */
    if (anim_t > 0.01f)
    {
        lv_opa_t hud_opa = (lv_opa_t) (anim_t * anim_t * (float) LV_OPA_COVER);
        lv_color_t wc = lv_color_make(0xFF, 0xFF, 0xFF);

        /*  瞄准框（8段直角拐角线） */
        float hud_x = wcx + (R_h_s - 20.0f * cam_scale);
        float hud_w = (R_s_s - R_h_s) + 40.0f * cam_scale;
        float hud_h = 36.0f * cam_scale;
        float hud_y = wcy - hud_h / 2.0f;
        float corner = 8.0f * cam_scale;

        /* 左上 */
        draw_line_f(draw_ctx, hud_x + corner, hud_y, hud_x, hud_y, wc, 1, hud_opa);
        draw_line_f(draw_ctx, hud_x, hud_y, hud_x, hud_y + corner, wc, 1, hud_opa);
        /* 左下 */
        draw_line_f(draw_ctx, hud_x + corner, hud_y + hud_h, hud_x, hud_y + hud_h, wc, 1, hud_opa);
        draw_line_f(draw_ctx, hud_x, hud_y + hud_h, hud_x, hud_y + hud_h - corner, wc, 1, hud_opa);
        /* 右上 */
        draw_line_f(draw_ctx, hud_x + hud_w - corner, hud_y, hud_x + hud_w, hud_y, wc, 1, hud_opa);
        draw_line_f(draw_ctx, hud_x + hud_w, hud_y, hud_x + hud_w, hud_y + corner, wc, 1, hud_opa);
        /* 右下 */
        draw_line_f(draw_ctx, hud_x + hud_w - corner, hud_y + hud_h, hud_x + hud_w, hud_y + hud_h, wc, 1, hud_opa);
        draw_line_f(draw_ctx, hud_x + hud_w, hud_y + hud_h, hud_x + hud_w, hud_y + hud_h - corner, wc, 1, hud_opa);

        /*  激光射线（中段最亮，分段渐变模拟） */
        float text_start_x = hud_x + hud_w + 20.0f * cam_scale;
        float text_end_x = text_start_x + 130.0f * cam_scale;
        float laser_left = wcx - R_h_s * 0.5f; /* 从盘面内侧延伸至文字区 */
        int laser_segs = 14;

        for (int i = 0; i < laser_segs; i++)
        {
            float fa = (float) i / (float) laser_segs;
            float fb = (float) (i + 1) / (float) laser_segs;
            float lx1 = laser_left + fa * (text_end_x - laser_left);
            float lx2 = laser_left + fb * (text_end_x - laser_left);

            /* 亮度包络：0.3前渐亮、0.3~0.8全亮、0.8后渐暗 */
            float fc = (fa + fb) * 0.5f;
            float bright;
            if (fc < 0.3f)
                bright = fc / 0.3f * 0.8f;
            else if (fc < 0.8f)
                bright = 0.8f;
            else
                bright = (1.0f - fc) / 0.2f * 0.8f;

            lv_opa_t l_opa = (lv_opa_t) (bright * anim_t * (float) LV_OPA_COVER);
            draw_line_f(draw_ctx, lx1, wcy, lx2, wcy, wc, 1, l_opa);
        }

        /*  分色数字时钟（HH : MM : SS）
         *    所有字符使用相同的 ty_mid（垂直中心线），确保完全水平对齐 */
        const lv_font_t *big_font = &lv_font_montserrat_28;
        lv_coord_t big_h = (lv_coord_t) big_font->line_height;

        /* 字符垂直中心：悬浮在激光线正上方 */
        float ty_mid = wcy - (float) big_h / 2.0f - 2.0f;

        char str_h[4], str_m[4], str_s[4];
        snprintf(str_h, sizeof(str_h), "%02d", now->tm_hour);
        snprintf(str_m, sizeof(str_m), "%02d", now->tm_min);
        snprintf(str_s, sizeof(str_s), "%02d", now->tm_sec);

        /* 字符间距 */
        const float GAP = 4.0f;
        lv_coord_t w_colon = lv_txt_get_width(":", 1, big_font, 0, LV_TEXT_FLAG_NONE);
        float cur_x = text_start_x;

        /* 时 - 纯白 */
        cur_x = draw_label_left(draw_ctx, cur_x, ty_mid, str_h, COLOR_HOUR, big_font, hud_opa);
        cur_x += GAP;

        /* 冒号 - 低透明度白色，与数字同基线 */
        cur_x = draw_label_left(draw_ctx,
                                cur_x,
                                ty_mid,
                                ":",
                                lv_color_make(0xFF, 0xFF, 0xFF),
                                big_font,
                                (lv_opa_t) (0.45f * (float) LV_OPA_COVER));
        (void) w_colon; /* 已通过 draw_label_left 内部宽度计算推进 */
        cur_x += GAP;

        /* 分 - 荧光绿 */
        cur_x = draw_label_left(draw_ctx, cur_x, ty_mid, str_m, COLOR_MIN, big_font, hud_opa);
        cur_x += GAP;

        /* 冒号 */
        cur_x = draw_label_left(draw_ctx,
                                cur_x,
                                ty_mid,
                                ":",
                                lv_color_make(0xFF, 0xFF, 0xFF),
                                big_font,
                                (lv_opa_t) (0.45f * (float) LV_OPA_COVER));
        cur_x += GAP;

        /* 秒 - 赛博橙 */
        draw_label_left(draw_ctx, cur_x, ty_mid, str_s, COLOR_SEC, big_font, hud_opa);
    }

    /* 轴心点：橙色外圈 + 黑色内芯 */
    draw_dot_f(draw_ctx, wcx, wcy, 5.0f, COLOR_SEC, LV_OPA_COVER);
    draw_dot_f(draw_ctx, wcx, wcy, 2.0f, lv_color_make(0x00, 0x00, 0x00), LV_OPA_COVER);
}

/**
 * @brief 动画定时器回调（约 16ms / 60fps）
 */
static void anim_timer_cb(lv_timer_t *timer)
{
    (void) timer;

    uint32_t now_ms = lv_tick_get();
    uint32_t dt_raw = now_ms - s_last_ms;
    s_last_ms = now_ms;

    float dt_s = (float) dt_raw / 1000.0f;
    if (dt_s > 0.05f)
        dt_s = 0.05f;

    float target = s_locked ? 1.0f : 0.0f;
    if (target > s_t_raw)
        s_t_raw = s_t_raw + ANIM_SPEED * dt_s;
    else
        s_t_raw = s_t_raw - ANIM_SPEED * dt_s;

    if (s_t_raw > 1.0f)
        s_t_raw = 1.0f;
    if (s_t_raw < 0.0f)
        s_t_raw = 0.0f;

    s_t = ease_in_out_cubic(s_t_raw);

    if (s_watch_obj != NULL)
        lv_obj_invalidate(s_watch_obj);
}

/**
 * @brief 点击事件：切换普通 / 锁定
 */
static void on_click_cb(lv_event_t *e)
{
    (void) e;
    s_locked = s_locked ? 0 : 1;
}

/**
 * @brief 创建极光锁定表盘界面
 */
static void create_user_interface(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    s_watch_obj = lv_obj_create(scr);
    lv_obj_set_size(s_watch_obj, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_watch_obj, 0, 0);
    lv_obj_set_style_bg_opa(s_watch_obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_watch_obj, 0, 0);
    lv_obj_set_style_pad_all(s_watch_obj, 0, 0);
    lv_obj_clear_flag(s_watch_obj, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_add_event_cb(s_watch_obj, draw_watch_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(s_watch_obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_watch_obj, on_click_cb, LV_EVENT_CLICKED, NULL);

    s_last_ms = lv_tick_get();
    s_anim_timer = lv_timer_create(anim_timer_cb, 16, NULL);
}

/**
 * @brief 清理界面资源
 */
static void cleanup_user_interface(void)
{
    if (s_anim_timer != NULL)
    {
        lv_timer_del(s_anim_timer);
        s_anim_timer = NULL;
    }
    s_watch_obj = NULL;
}

/*********************
 *  USER CODE END
 *********************/

/*********************
 *   SYSTEM FUNCTIONS
 *  以下代码由系统调用，请勿修改
 *********************/

/**
 * @brief 应用初始化入口（系统调用）
 */
int app_init(void)
{
    create_user_interface();
    return 0;
}

/**
 * @brief 应用清理入口（系统调用）
 */
int app_cleanup(void)
{
    cleanup_user_interface();
    return 0;
}

/**
 * @brief 获取应用元数据（系统调用）
 */
static const lv_demo_metadata_t app_metadata = {.name = "Aurora Lock Dial",
                                                .version = "1.0.0",
                                                .author = "Generated",
                                                .description =
                                                    "Polar axis tracking lock watchface - white/green/orange tri-ring"};

const lv_demo_metadata_t *app_get_metadata(void)
{
    return &app_metadata;
}
