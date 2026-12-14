/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
#ifndef GL_WARP_SINE_H
#define GL_WARP_SINE_H

0, static_cast<float>(0.19633), static_cast<float>(0.392541), static_cast<float>(0.588517),
    static_cast<float>(0.784137), static_cast<float>(0.979285), static_cast<float>(1.17384),
    static_cast<float>(1.3677), static_cast<float>(1.56072), static_cast<float>(1.75281),
    static_cast<float>(1.94384), static_cast<float>(2.1337), static_cast<float>(2.32228),
    static_cast<float>(2.50945), static_cast<float>(2.69512), static_cast<float>(2.87916),
    static_cast<float>(3.06147), static_cast<float>(3.24193), static_cast<float>(3.42044),
    static_cast<float>(3.59689), static_cast<float>(3.77117), static_cast<float>(3.94319),
    static_cast<float>(4.11282), static_cast<float>(4.27998), static_cast<float>(4.44456),
    static_cast<float>(4.60647), static_cast<float>(4.76559), static_cast<float>(4.92185),
    static_cast<float>(5.07515), static_cast<float>(5.22538), static_cast<float>(5.37247),
    static_cast<float>(5.51632), static_cast<float>(5.65685), static_cast<float>(5.79398),
    static_cast<float>(5.92761), static_cast<float>(6.05767), static_cast<float>(6.18408),
    static_cast<float>(6.30677), static_cast<float>(6.42566), static_cast<float>(6.54068),
    static_cast<float>(6.65176), static_cast<float>(6.75883), static_cast<float>(6.86183),
    static_cast<float>(6.9607), static_cast<float>(7.05537), static_cast<float>(7.14579),
    static_cast<float>(7.23191), static_cast<float>(7.31368), static_cast<float>(7.39104),
    static_cast<float>(7.46394), static_cast<float>(7.53235), static_cast<float>(7.59623),
    static_cast<float>(7.65552), static_cast<float>(7.71021), static_cast<float>(7.76025),
    static_cast<float>(7.80562), static_cast<float>(7.84628), static_cast<float>(7.88222),
    static_cast<float>(7.91341), static_cast<float>(7.93984), static_cast<float>(7.96148),
    static_cast<float>(7.97832), static_cast<float>(7.99036), static_cast<float>(7.99759), 8,
    static_cast<float>(7.99759), static_cast<float>(7.99036), static_cast<float>(7.97832),
    static_cast<float>(7.96148), static_cast<float>(7.93984), static_cast<float>(7.91341),
    static_cast<float>(7.88222), static_cast<float>(7.84628), static_cast<float>(7.80562),
    static_cast<float>(7.76025), static_cast<float>(7.71021), static_cast<float>(7.65552),
    static_cast<float>(7.59623), static_cast<float>(7.53235), static_cast<float>(7.46394),
    static_cast<float>(7.39104), static_cast<float>(7.31368), static_cast<float>(7.23191),
    static_cast<float>(7.14579), static_cast<float>(7.05537), static_cast<float>(6.9607),
    static_cast<float>(6.86183), static_cast<float>(6.75883), static_cast<float>(6.65176),
    static_cast<float>(6.54068), static_cast<float>(6.42566), static_cast<float>(6.30677),
    static_cast<float>(6.18408), static_cast<float>(6.05767), static_cast<float>(5.92761),
    static_cast<float>(5.79398), static_cast<float>(5.65685), static_cast<float>(5.51632),
    static_cast<float>(5.37247), static_cast<float>(5.22538), static_cast<float>(5.07515),
    static_cast<float>(4.92185), static_cast<float>(4.76559), static_cast<float>(4.60647),
    static_cast<float>(4.44456), static_cast<float>(4.27998), static_cast<float>(4.11282),
    static_cast<float>(3.94319), static_cast<float>(3.77117), static_cast<float>(3.59689),
    static_cast<float>(3.42044), static_cast<float>(3.24193), static_cast<float>(3.06147),
    static_cast<float>(2.87916), static_cast<float>(2.69512), static_cast<float>(2.50945),
    static_cast<float>(2.32228), static_cast<float>(2.1337), static_cast<float>(1.94384),
    static_cast<float>(1.75281), static_cast<float>(1.56072), static_cast<float>(1.3677),
    static_cast<float>(1.17384), static_cast<float>(0.979285), static_cast<float>(0.784137),
    static_cast<float>(0.588517), static_cast<float>(0.392541), static_cast<float>(0.19633),
    static_cast<float>(9.79717e-16), static_cast<float>(-0.19633), static_cast<float>(-0.392541),
    static_cast<float>(-0.588517), static_cast<float>(-0.784137), static_cast<float>(-0.979285),
    static_cast<float>(-1.17384), static_cast<float>(-1.3677), static_cast<float>(-1.56072),
    static_cast<float>(-1.75281), static_cast<float>(-1.94384), static_cast<float>(-2.1337),
    static_cast<float>(-2.32228), static_cast<float>(-2.50945), static_cast<float>(-2.69512),
    static_cast<float>(-2.87916), static_cast<float>(-3.06147), static_cast<float>(-3.24193),
    static_cast<float>(-3.42044), static_cast<float>(-3.59689), static_cast<float>(-3.77117),
    static_cast<float>(-3.94319), static_cast<float>(-4.11282), static_cast<float>(-4.27998),
    static_cast<float>(-4.44456), static_cast<float>(-4.60647), static_cast<float>(-4.76559),
    static_cast<float>(-4.92185), static_cast<float>(-5.07515), static_cast<float>(-5.22538),
    static_cast<float>(-5.37247), static_cast<float>(-5.51632), static_cast<float>(-5.65685),
    static_cast<float>(-5.79398), static_cast<float>(-5.92761), static_cast<float>(-6.05767),
    static_cast<float>(-6.18408), static_cast<float>(-6.30677), static_cast<float>(-6.42566),
    static_cast<float>(-6.54068), static_cast<float>(-6.65176), static_cast<float>(-6.75883),
    static_cast<float>(-6.86183), static_cast<float>(-6.9607), static_cast<float>(-7.05537),
    static_cast<float>(-7.14579), static_cast<float>(-7.23191), static_cast<float>(-7.31368),
    static_cast<float>(-7.39104), static_cast<float>(-7.46394), static_cast<float>(-7.53235),
    static_cast<float>(-7.59623), static_cast<float>(-7.65552), static_cast<float>(-7.71021),
    static_cast<float>(-7.76025), static_cast<float>(-7.80562), static_cast<float>(-7.84628),
    static_cast<float>(-7.88222), static_cast<float>(-7.91341), static_cast<float>(-7.93984),
    static_cast<float>(-7.96148), static_cast<float>(-7.97832), static_cast<float>(-7.99036),
    static_cast<float>(-7.99759), -8, static_cast<float>(-7.99759), static_cast<float>(-7.99036),
    static_cast<float>(-7.97832), static_cast<float>(-7.96148), static_cast<float>(-7.93984),
    static_cast<float>(-7.91341), static_cast<float>(-7.88222), static_cast<float>(-7.84628),
    static_cast<float>(-7.80562), static_cast<float>(-7.76025), static_cast<float>(-7.71021),
    static_cast<float>(-7.65552), static_cast<float>(-7.59623), static_cast<float>(-7.53235),
    static_cast<float>(-7.46394), static_cast<float>(-7.39104), static_cast<float>(-7.31368),
    static_cast<float>(-7.23191), static_cast<float>(-7.14579), static_cast<float>(-7.05537),
    static_cast<float>(-6.9607), static_cast<float>(-6.86183), static_cast<float>(-6.75883),
    static_cast<float>(-6.65176), static_cast<float>(-6.54068), static_cast<float>(-6.42566),
    static_cast<float>(-6.30677), static_cast<float>(-6.18408), static_cast<float>(-6.05767),
    static_cast<float>(-5.92761), static_cast<float>(-5.79398), static_cast<float>(-5.65685),
    static_cast<float>(-5.51632), static_cast<float>(-5.37247), static_cast<float>(-5.22538),
    static_cast<float>(-5.07515), static_cast<float>(-4.92185), static_cast<float>(-4.76559),
    static_cast<float>(-4.60647), static_cast<float>(-4.44456), static_cast<float>(-4.27998),
    static_cast<float>(-4.11282), static_cast<float>(-3.94319), static_cast<float>(-3.77117),
    static_cast<float>(-3.59689), static_cast<float>(-3.42044), static_cast<float>(-3.24193),
    static_cast<float>(-3.06147), static_cast<float>(-2.87916), static_cast<float>(-2.69512),
    static_cast<float>(-2.50945), static_cast<float>(-2.32228), static_cast<float>(-2.1337),
    static_cast<float>(-1.94384), static_cast<float>(-1.75281), static_cast<float>(-1.56072),
    static_cast<float>(-1.3677), static_cast<float>(-1.17384), static_cast<float>(-0.979285),
    static_cast<float>(-0.784137), static_cast<float>(-0.588517), static_cast<float>(-0.392541),
    static_cast<float>(-0.19633),

#endif // GL_WARP_SINE_H
