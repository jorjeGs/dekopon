// SPDX-FileCopyrightText: PortStar contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#version 450 core
#extension GL_ARB_separate_shader_objects : enable

layout (location = 0) in vec2 frag_texcoord;
layout (location = 0) out vec4 color;
layout (set = 0, binding = 0) uniform sampler2D stars_texture;

void main() {
    color = texture(stars_texture, frag_texcoord);
}
