#include "i18n.hpp"
#include "ui.hpp"
#include <cstdint>
#include <cstring>
#include <imgui_vita.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/touch.h>
#include <vector>
#include <vitaGL.h>

extern "C" {
int _newlib_heap_size_user = 192 * 1024 * 1024;
void __wrap_invoke_splashscreen(void) {}
void __wrap_clear_splashscreen(void) {}
}

namespace {

void renderImGuiDrawData(ImDrawData *draw_data) {
    if (!draw_data || draw_data->CmdListsCount <= 0) {
        return;
    }

    ImGuiIO &io = ImGui::GetIO();
    int fb_width = static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x);
    int fb_height = static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y);
    if (fb_width <= 0 || fb_height <= 0) {
        return;
    }

    draw_data->ScaleClipRects(io.DisplayFramebufferScale);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_TEXTURE_2D);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    glActiveTexture(GL_TEXTURE0);
    glClientActiveTexture(GL_TEXTURE0);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4ub(255, 255, 255, 255);

    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);

    glViewport(0, 0, fb_width, fb_height);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, io.DisplaySize.x, io.DisplaySize.y, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    static std::vector<float> pos_buf;
    static std::vector<float> uv_buf;
    static std::vector<uint32_t> col_buf;

    for (int n = 0; n < draw_data->CmdListsCount; n++) {
        const ImDrawList *cmd_list = draw_data->CmdLists[n];
        const int vtx_count = cmd_list->VtxBuffer.Size;
        const ImDrawIdx *idx_buffer = cmd_list->IdxBuffer.Data;
        if (vtx_count <= 0) continue;

        pos_buf.resize(static_cast<size_t>(vtx_count) * 2);
        uv_buf.resize(static_cast<size_t>(vtx_count) * 2);
        col_buf.resize(static_cast<size_t>(vtx_count));

        for (int i = 0; i < vtx_count; i++) {
            const ImDrawVert &v = cmd_list->VtxBuffer.Data[i];
            pos_buf[i * 2 + 0] = v.pos.x;
            pos_buf[i * 2 + 1] = v.pos.y;
            uv_buf[i * 2 + 0] = v.uv.x;
            uv_buf[i * 2 + 1] = v.uv.y;
            col_buf[i] = v.col;
        }

        glVertexPointer(2, GL_FLOAT, 0, pos_buf.data());
        glTexCoordPointer(2, GL_FLOAT, 0, uv_buf.data());
        glColorPointer(4, GL_UNSIGNED_BYTE, 0, col_buf.data());

        for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; cmd_i++) {
            const ImDrawCmd *pcmd = &cmd_list->CmdBuffer.Data[cmd_i];
            if (pcmd->UserCallback) {
                pcmd->UserCallback(cmd_list, pcmd);
            } else {
                GLuint tex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(pcmd->TextureId));
                if (tex != 0) {
                    glEnable(GL_TEXTURE_2D);
                    glBindTexture(GL_TEXTURE_2D, tex);
                } else {
                    glDisable(GL_TEXTURE_2D);
                }
                int sx = static_cast<int>(pcmd->ClipRect.x);
                int sy = static_cast<int>(fb_height - pcmd->ClipRect.w);
                int sw = static_cast<int>(pcmd->ClipRect.z - pcmd->ClipRect.x);
                int sh = static_cast<int>(pcmd->ClipRect.w - pcmd->ClipRect.y);
                if (sx < 0) {
                    sw += sx;
                    sx = 0;
                }
                if (sy < 0) {
                    sh += sy;
                    sy = 0;
                }
                if (sx + sw > fb_width) sw = fb_width - sx;
                if (sy + sh > fb_height) sh = fb_height - sy;
                if (sw > 0 && sh > 0 && pcmd->ElemCount > 0) {
                    glScissor(sx, sy, sw, sh);
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(pcmd->ElemCount), GL_UNSIGNED_SHORT, idx_buffer);
                }
            }
            idx_buffer += pcmd->ElemCount;
        }
    }

    glEnable(GL_TEXTURE_2D);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisable(GL_SCISSOR_TEST);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

}

int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);

    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);

    SceAppUtilInitParam app_init{};
    SceAppUtilBootParam app_boot{};
    sceAppUtilInit(&app_init, &app_boot);
    SceCommonDialogConfigParam cd_param;
    sceCommonDialogConfigParamInit(&cd_param);
    sceCommonDialogSetConfigParam(&cd_param);

    vglSetDisplayCallback(NULL);
    vglUseVramForUSSE(GL_TRUE);
    vglSetParamBufferSize(0x1000000);
    vglSetCircularPoolSize(0x600000);
    vglInitExtended(0, 960, 544, 0x1800000, SCE_GXM_MULTISAMPLE_4X);
    vglWaitVblankStart(GL_TRUE);

    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen | ImGuiConfigFlags_NavEnableGamepad;

    static const ImWchar kEuroRanges[] = {
        0x0020, 0x00FF,
        0x2010, 0x2026,
        0
    };
    if (!io.Fonts->AddFontFromFileTTF("app0:assets/font.ttf", 16.0f, nullptr, kEuroRanges)) {
        io.Fonts->AddFontDefault();
    }

    ImGui_ImplVitaGL_Init();
    io.IniFilename = nullptr;
    io.RenderDrawListsFn = nullptr;
    io.ConfigFlags = ImGuiConfigFlags_IsTouchScreen | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.MouseDrawCursor = false;

    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    SceTouchPanelInfo touch_info{};
    bool has_touch_info = (sceTouchGetPanelInfo(SCE_TOUCH_PORT_FRONT, &touch_info) >= 0) &&
                          (touch_info.maxAaX > touch_info.minAaX) &&
                          (touch_info.maxAaY > touch_info.minAaY);

    I18n::init();

    BubblixUI ui;
    ui.init();

    SceCtrlData pad{};
    SceTouchData touch{};
    uint32_t prev_buttons = 0;
    uint64_t prev_time_us = sceKernelGetProcessTimeWide();

    while (true) {
        uint64_t now_us = sceKernelGetProcessTimeWide();
        float dt = (now_us > prev_time_us) ? (static_cast<float>(now_us - prev_time_us) / 1000000.0f) : (1.0f / 60.0f);
        prev_time_us = now_us;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 1.0f / 240.0f) dt = 1.0f / 240.0f;

        if (!io.Fonts->TexID) {
            ImGui_ImplVitaGL_CreateDeviceObjects();
        }

        std::memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);

        std::memset(&touch, 0, sizeof(touch));
        sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);

        ui.beginInputFrame(pad, prev_buttons, touch, has_touch_info ? &touch_info : nullptr, dt);
        prev_buttons = pad.buttons;

        ImGui::NewFrame();
        ui.render();

        glViewport(0, 0, 960, 544);
        glClearColor(0.071f, 0.086f, 0.122f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui::Render();
        renderImGuiDrawData(ImGui::GetDrawData());
        vglSwapBuffers(ui.isImeActive() ? GL_TRUE : GL_FALSE);
    }

    ui.shutdown();
    ImGui_ImplVitaGL_Shutdown();
    ImGui::DestroyContext();
    sceAppUtilShutdown();
    sceKernelExitProcess(0);
    return 0;
}
