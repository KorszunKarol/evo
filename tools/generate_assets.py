#!/usr/bin/env python3
"""
Evolution Asset Forge v2 — Enhanced Procedural Texture Generator
Higher fidelity, richer detail, more organic variation.
"""

import os
import sys
import math
import random
from pathlib import Path
from typing import Tuple
import numpy as np
from PIL import Image, ImageFilter, ImageEnhance

rng = np.random.default_rng(42)
ASSETS_DIR = Path(__file__).parent.parent / "assets" / "textures"

# ─── Core Noise Functions ──────────────────────────────────────────────────

def hash2d(x, y, seed=0):
    px = np.floor(x).astype(np.int64)
    py = np.floor(y).astype(np.int64)
    h = px * 374761393 + py * 668265263 + seed * 1013904223
    h = (h ^ (h >> 13)) * 1274126177
    h = h ^ (h >> 16)
    return (h & 0x7FFFFFFF) / 0x7FFFFFFF

def fade(t):
    return t * t * t * (t * (t * 6 - 15) + 10)

def perlin2d(w, h, scale=1.0, octaves=4, persistence=0.5, lacunarity=2.0, seed=0):
    result = np.zeros((h, w), dtype=np.float64)
    amplitude = 1.0
    frequency = scale
    max_amp = 0.0
    
    x_coords = np.linspace(0, w, w, endpoint=False)
    y_coords = np.linspace(0, h, h, endpoint=False)
    xv, yv = np.meshgrid(x_coords, y_coords)
    
    for o in range(octaves):
        sx = xv * frequency
        sy = yv * frequency
        px = np.floor(sx).astype(np.int64)
        py = np.floor(sy).astype(np.int64)
        fx = sx - px
        fy = sy - py
        u = fade(fx)
        v = fade(fy)
        
        h00 = hash2d(px, py, seed + o * 7)
        h10 = hash2d(px + 1, py, seed + o * 7)
        h01 = hash2d(px, py + 1, seed + o * 7)
        h11 = hash2d(px + 1, py + 1, seed + o * 7)
        
        n0 = h00 + (h10 - h00) * u
        n1 = h01 + (h11 - h01) * u
        noise = n0 + (n1 - n0) * v
        
        result += noise * amplitude
        max_amp += amplitude
        amplitude *= persistence
        frequency *= lacunarity
    
    return result / max_amp

def fbm(w, h, scale=1.0, octaves=6, seed=0):
    """Fractal Brownian Motion with more detail."""
    return perlin2d(w, h, scale=scale, octaves=octaves, persistence=0.5, lacunarity=2.2, seed=seed)

def ridged(w, h, scale=1.0, octaves=6, seed=0):
    """Ridged multifractal — sharp ridges, good for mountains/rock."""
    result = np.zeros((h, w), dtype=np.float64)
    amplitude = 1.0
    frequency = scale
    max_amp = 0.0
    
    x_coords = np.linspace(0, w, w, endpoint=False)
    y_coords = np.linspace(0, h, h, endpoint=False)
    xv, yv = np.meshgrid(x_coords, y_coords)
    
    prev = 1.0
    for o in range(octaves):
        sx = xv * frequency
        sy = yv * frequency
        px = np.floor(sx).astype(np.int64)
        py = np.floor(sy).astype(np.int64)
        fx = sx - px
        fy = sy - py
        u = fade(fx)
        v = fade(fy)
        
        h00 = hash2d(px, py, seed + o * 7)
        h10 = hash2d(px + 1, py, seed + o * 7)
        h01 = hash2d(px, py + 1, seed + o * 7)
        h11 = hash2d(px + 1, py + 1, seed + o * 7)
        
        n0 = h00 + (h10 - h00) * u
        n1 = h01 + (h11 - h01) * u
        noise = n0 + (n1 - n0) * v
        
        signal = 1.0 - abs(noise * 2 - 1)
        signal *= signal
        signal *= prev
        prev = signal
        
        result += signal * amplitude
        max_amp += amplitude
        amplitude *= 0.5
        frequency *= 2.2
    
    return result / max_amp

def voronoi(w, h, num_points=32, seed=0):
    rng_local = np.random.default_rng(seed)
    points = rng_local.random((num_points, 2))
    points[:, 0] *= w
    points[:, 1] *= h
    
    x = np.arange(w)
    y = np.arange(h)
    xv, yv = np.meshgrid(x, y)
    
    distances = np.full((h, w), np.inf)
    
    for px, py in points:
        d = np.sqrt((xv - px) ** 2 + (yv - py) ** 2)
        mask = d < distances
        distances[mask] = d[mask]
    
    return distances / distances.max()

def cellular(w, h, scale=1.0, seed=0):
    dist = voronoi(w, h, num_points=int(scale * 40), seed=seed)
    return 1.0 - dist

def turbulence(w, h, scale=1.0, octaves=6, seed=0):
    """Absolute value noise — good for marble/wood."""
    result = np.zeros((h, w))
    amplitude = 1.0
    frequency = scale
    max_val = 0.0
    
    x_coords = np.linspace(0, w, w, endpoint=False)
    y_coords = np.linspace(0, h, h, endpoint=False)
    xv, yv = np.meshgrid(x_coords, y_coords)
    
    for o in range(octaves):
        sx = xv * frequency
        sy = yv * frequency
        px = np.floor(sx).astype(np.int64)
        py = np.floor(sy).astype(np.int64)
        fx = sx - px
        fy = sy - py
        u = fade(fx)
        v = fade(fy)
        
        h00 = hash2d(px, py, seed + o * 7)
        h10 = hash2d(px + 1, py, seed + o * 7)
        h01 = hash2d(px, py + 1, seed + o * 7)
        h11 = hash2d(px + 1, py + 1, seed + o * 7)
        
        n0 = h00 + (h10 - h00) * u
        n1 = h01 + (h11 - h01) * u
        noise = abs(n0 + (n1 - n0) * v - 0.5) * 2
        
        result += noise * amplitude
        max_val += amplitude
        amplitude *= 0.5
        frequency *= 2.0
    
    return result / max_val

def wave_interference(w, h, num_sources=5, seed=0):
    rng_local = np.random.default_rng(seed)
    x = np.linspace(0, 1, w)
    y = np.linspace(0, 1, h)
    xv, yv = np.meshgrid(x, y)
    
    result = np.zeros((h, w))
    for _ in range(num_sources):
        sx, sy = rng_local.random(2)
        freq = rng_local.uniform(20, 80)
        phase = rng_local.uniform(0, 2 * math.pi)
        d = np.sqrt((xv - sx) ** 2 + (yv - sy) ** 2)
        result += np.sin(d * freq + phase)
    
    result = result / num_sources
    return (result + 1) / 2

def normal_from_height(height_map, strength=2.0):
    h, w = height_map.shape
    dx = np.zeros_like(height_map)
    dy = np.zeros_like(height_map)
    
    dx[:, :-1] = height_map[:, 1:] - height_map[:, :-1]
    dy[:-1, :] = height_map[1:, :] - height_map[:-1, :]
    
    dx *= strength * w / 256.0
    dy *= strength * h / 256.0
    
    normal = np.zeros((h, w, 3), dtype=np.float32)
    normal[:, :, 0] = -dx
    normal[:, :, 1] = dy
    normal[:, :, 2] = 1.0
    
    length = np.sqrt(normal[:, :, 0]**2 + normal[:, :, 1]**2 + normal[:, :, 2]**2)
    length = np.where(length == 0, 1, length)
    normal = normal / length[:, :, np.newaxis]
    normal = (normal + 1.0) / 2.0
    return np.clip(normal, 0, 1)

def to_image(arr):
    if arr.ndim == 2:
        uint8 = (np.clip(arr, 0, 1) * 255).astype(np.uint8)
        return Image.fromarray(uint8, mode='L')
    else:
        uint8 = (np.clip(arr, 0, 1) * 255).astype(np.uint8)
        return Image.fromarray(uint8)

def detail_overlay(base, detail_strength=0.15, seed=999):
    """Add high-frequency detail noise for richness."""
    h, w = base.shape[:2]
    detail = perlin2d(w, h, scale=0.08, octaves=4, seed=seed)
    detail = (detail - 0.5) * detail_strength
    if base.ndim == 3:
        return np.clip(base + detail[:, :, np.newaxis], 0, 1)
    return np.clip(base + detail, 0, 1)

def color_gradient(t, colors):
    """Multi-stop color gradient. colors = [(pos, r, g, b), ...]"""
    result = np.zeros((*t.shape, 3))
    colors = sorted(colors, key=lambda c: c[0])
    
    for i in range(len(colors) - 1):
        p0, c0 = colors[i][0], np.array(colors[i][1:])
        p1, c1 = colors[i + 1][0], np.array(colors[i + 1][1:])
        mask = (t >= p0) & (t < p1)
        local_t = (t[mask] - p0) / (p1 - p0)
        result[mask] = c0 * (1 - local_t[:, np.newaxis]) + c1 * local_t[:, np.newaxis]
    
    # Handle edge cases
    result[t <= colors[0][0]] = colors[0][1:]
    result[t >= colors[-1][0]] = colors[-1][1:]
    return result

# ─── Texture Generators ────────────────────────────────────────────────────

def generate_grass(size=512):
    print("  Generating grass v2...")
    
    # Layered noise for organic variation
    base = fbm(size, size, scale=0.006, octaves=8, seed=1)
    medium = fbm(size, size, scale=0.02, octaves=5, seed=2)
    fine = fbm(size, size, scale=0.06, octaves=4, seed=3)
    
    # Dead patches and worn areas
    dead_zones = fbm(size, size, scale=0.015, octaves=3, seed=4)
    dead_mask = np.where(dead_zones > 0.6, 1.0, 0.0) * 0.4
    
    # Moss clumps
    moss = cellular(size, size, scale=0.4, seed=5)
    moss_mask = np.where(moss > 0.65, 0.25, 0.0)
    
    # Composite terrain value
    terrain_val = base * 0.4 + medium * 0.35 + fine * 0.25
    terrain_val = terrain_val * (1 - dead_mask * 0.3) + moss_mask
    
    # Rich color gradient
    color = color_gradient(terrain_val, [
        (0.0,  0.08, 0.20, 0.04),   # Deep shadow
        (0.2,  0.15, 0.35, 0.08),   # Dark grass
        (0.4,  0.28, 0.52, 0.12),   # Mid green
        (0.55, 0.42, 0.68, 0.18),   # Healthy green
        (0.7,  0.55, 0.75, 0.22),   # Light green
        (0.85, 0.68, 0.82, 0.28),   # Yellow-green tips
        (1.0,  0.75, 0.85, 0.35),   # Sunlit
    ])
    
    # Add dead brown patches
    brown = np.array([0.45, 0.38, 0.22])
    color = color * (1 - dead_mask[:, :, np.newaxis]) + brown * dead_mask[:, :, np.newaxis]
    
    # Add moss tint
    moss_color = np.array([0.35, 0.55, 0.20])
    color = color * (1 - moss_mask[:, :, np.newaxis] * 0.5) + moss_color * moss_mask[:, :, np.newaxis] * 0.5
    
    # Detail overlay
    color = detail_overlay(color, 0.1, seed=10)
    
    # Height map
    height = base * 0.4 + medium * 0.3 + fine * 0.2 + moss * 0.1
    height = detail_overlay(height, 0.2, seed=11)
    normal = normal_from_height(height, strength=4.0)
    
    return to_image(color), to_image(normal)

def generate_dirt(size=512):
    print("  Generating dirt v2...")
    
    base = fbm(size, size, scale=0.008, octaves=7, seed=10)
    pebbles = cellular(size, size, scale=0.7, seed=11)
    cracks = fbm(size, size, scale=0.025, octaves=4, seed=12)
    
    # Pebble mask with better falloff
    pebble_mask = np.clip((pebbles - 0.5) * 3.0, 0, 1) * 0.8
    
    # Crack network
    crack_mask = np.where(np.abs(cracks - 0.5) < 0.04, 1.0, 0.0)
    
    # Moisture variation
    moisture = fbm(size, size, scale=0.015, octaves=3, seed=13)
    wet_mask = np.where(moisture > 0.65, 0.3, 0.0)
    
    terrain_val = base * 0.5 + pebbles * 0.2
    
    color = color_gradient(terrain_val, [
        (0.0,  0.12, 0.06, 0.03),   # Deep wet
        (0.25, 0.22, 0.12, 0.06),   # Dark soil
        (0.5,  0.38, 0.24, 0.10),   # Rich brown
        (0.7,  0.52, 0.35, 0.16),   # Dry earth
        (0.85, 0.62, 0.45, 0.22),   # Dusty
        (1.0,  0.72, 0.55, 0.30),   # Light dust
    ])
    
    # Pebbles
    pebble_color = np.array([0.58, 0.52, 0.42])
    color = color * (1 - pebble_mask[:, :, np.newaxis]) + pebble_color * pebble_mask[:, :, np.newaxis]
    
    # Darken cracks
    color *= (1 - crack_mask[:, :, np.newaxis] * 0.5)
    
    # Wetness darkening
    color *= (1 - wet_mask[:, :, np.newaxis] * 0.2)
    
    color = detail_overlay(color, 0.08, seed=14)
    
    height = base * 0.35 + pebbles * 0.35 + cracks * 0.3
    normal = normal_from_height(height, strength=5.0)
    
    return to_image(color), to_image(normal)

def generate_rock(size=512):
    print("  Generating rock v2...")
    
    # Strata with domain warping
    x = np.linspace(0, 1, size)
    y = np.linspace(0, 1, size)
    xv, yv = np.meshgrid(x, y)
    
    warp = fbm(size, size, scale=0.008, octaves=3, seed=20) * 0.4
    warped_y = yv + warp
    strata_base = fbm(size, size, scale=0.015, octaves=3, seed=21)
    strata = np.sin(warped_y * 18 + strata_base * 4)
    strata = (strata + 1) / 2
    
    # Fractures
    fractures = cellular(size, size, scale=1.0, seed=22)
    fracture_mask = np.clip((fractures - 0.7) * 4.0, 0, 1)
    
    # Mineral veins
    veins = fbm(size, size, scale=0.006, octaves=5, seed=23)
    vein_mask = np.where(np.abs(veins - 0.5) < 0.06, 1.0, 0.0)
    
    # Weathering patches
    weather = fbm(size, size, scale=0.02, octaves=4, seed=24)
    weather_mask = np.where(weather > 0.7, 0.3, 0.0)
    
    terrain_val = strata * 0.6 + weather * 0.4
    
    color = color_gradient(terrain_val, [
        (0.0,  0.15, 0.15, 0.17),   # Deep shadow
        (0.25, 0.28, 0.28, 0.30),   # Dark grey
        (0.5,  0.42, 0.42, 0.45),   # Mid grey
        (0.7,  0.55, 0.55, 0.58),   # Light grey
        (0.85, 0.65, 0.63, 0.60),   # Weathered tan
        (1.0,  0.75, 0.72, 0.68),   # Lighter
    ])
    
    # Mineral veins (quartz/feldspar)
    mineral_color = np.array([0.72, 0.68, 0.55])
    color = color * (1 - vein_mask[:, :, np.newaxis]) + mineral_color * vein_mask[:, :, np.newaxis]
    
    # Darken fractures
    color *= (1 - fracture_mask[:, :, np.newaxis] * 0.6)
    
    # Weathering tint
    weather_color = np.array([0.55, 0.50, 0.40])
    color = color * (1 - weather_mask[:, :, np.newaxis] * 0.3) + weather_color * weather_mask[:, :, np.newaxis] * 0.3
    
    color = detail_overlay(color, 0.12, seed=25)
    
    height = strata * 0.4 + fractures * 0.35 + veins * 0.25
    normal = normal_from_height(height, strength=8.0)
    
    return to_image(color), to_image(normal)

def generate_sand(size=512):
    print("  Generating sand v2...")
    
    x = np.linspace(0, 1, size)
    y = np.linspace(0, 1, size)
    xv, yv = np.meshgrid(x, y)
    
    # Wind ripples with varying direction
    angle = fbm(size, size, scale=0.003, octaves=2, seed=30) * math.pi
    ripples = np.sin(xv * np.cos(angle) * 90 + yv * np.sin(angle) * 90)
    ripples = (ripples + 1) / 2
    
    # Cross-ripples
    angle2 = fbm(size, size, scale=0.005, octaves=2, seed=31) * math.pi
    ripples2 = np.sin(xv * np.cos(angle2) * 60 + yv * np.sin(angle2) * 60 + 1.5)
    ripples2 = (ripples2 + 1) / 2
    
    # Fine grain
    grain = fbm(size, size, scale=0.05, octaves=6, seed=32)
    
    # Shell fragments
    shells = fbm(size, size, scale=0.04, octaves=4, seed=33)
    shell_mask = np.where((shells > 0.9) & (grain > 0.5), 1.0, 0.0)
    
    # Wet sand near "water"
    wet = fbm(size, size, scale=0.01, octaves=3, seed=34)
    wet_mask = np.where(wet > 0.7, 0.25, 0.0)
    
    terrain_val = ripples * 0.3 + ripples2 * 0.2 + grain * 0.5
    
    color = color_gradient(terrain_val, [
        (0.0,  0.55, 0.45, 0.28),   # Wet dark
        (0.3,  0.68, 0.58, 0.35),   # Warm sand
        (0.5,  0.75, 0.65, 0.42),   # Golden
        (0.7,  0.82, 0.72, 0.48),   # Light
        (0.85, 0.88, 0.78, 0.52),   # Pale
        (1.0,  0.92, 0.85, 0.58),   # White sand
    ])
    
    # Shell fragments
    shell_color = np.array([0.90, 0.85, 0.75])
    color = color * (1 - shell_mask[:, :, np.newaxis]) + shell_color * shell_mask[:, :, np.newaxis]
    
    # Wet darkening
    color *= (1 - wet_mask[:, :, np.newaxis] * 0.25)
    
    color = detail_overlay(color, 0.08, seed=35)
    
    height = ripples * 0.35 + ripples2 * 0.25 + grain * 0.25 + shells * 0.15
    normal = normal_from_height(height, strength=3.0)
    
    return to_image(color), to_image(normal)

def generate_snow(size=512):
    print("  Generating snow v2...")
    
    drifts = fbm(size, size, scale=0.005, octaves=7, seed=40)
    crystals = fbm(size, size, scale=0.03, octaves=5, seed=41)
    sparkle = fbm(size, size, scale=0.08, octaves=3, seed=42)
    
    terrain_val = drifts * 0.6 + crystals * 0.3 + sparkle * 0.1
    
    color = color_gradient(terrain_val, [
        (0.0,  0.55, 0.62, 0.72),   # Shadow blue
        (0.3,  0.70, 0.78, 0.88),   # Mid blue-white
        (0.5,  0.82, 0.88, 0.94),   # Pure white-blue
        (0.75, 0.90, 0.92, 0.96),   # Bright
        (1.0,  0.95, 0.95, 0.98),   # Sparkle white
    ])
    
    # Sparkle highlights
    sparkle_mask = np.where(sparkle > 0.85, 0.2, 0.0)
    color += sparkle_mask[:, :, np.newaxis] * 0.15
    
    color = detail_overlay(color, 0.06, seed=43)
    
    height = drifts * 0.6 + crystals * 0.3 + sparkle * 0.1
    normal = normal_from_height(height, strength=2.0)
    
    return to_image(color), to_image(normal)

def generate_moss(size=512):
    print("  Generating moss v2...")
    
    base = fbm(size, size, scale=0.008, octaves=6, seed=50)
    pods = cellular(size, size, scale=0.5, seed=51)
    damp = fbm(size, size, scale=0.006, octaves=4, seed=52)
    
    pod_mask = np.clip((pods - 0.6) * 2.5, 0, 1) * 0.6
    damp_mask = np.where(damp > 0.65, 0.3, 0.0)
    
    terrain_val = base * 0.5 + pods * 0.3 + damp * 0.2
    
    color = color_gradient(terrain_val, [
        (0.0,  0.04, 0.15, 0.04),   # Deep shadow
        (0.25, 0.08, 0.28, 0.06),   # Dark moss
        (0.5,  0.15, 0.42, 0.10),   # Mid
        (0.7,  0.28, 0.58, 0.15),   # Bright
        (0.85, 0.40, 0.68, 0.22),   # Yellow-green
        (1.0,  0.52, 0.75, 0.30),   # Tips
    ])
    
    # Pod highlights
    pod_color = np.array([0.50, 0.72, 0.28])
    color = color * (1 - pod_mask[:, :, np.newaxis] * 0.5) + pod_color * pod_mask[:, :, np.newaxis] * 0.5
    
    color *= (1 - damp_mask[:, :, np.newaxis] * 0.2)
    color = detail_overlay(color, 0.1, seed=53)
    
    height = base * 0.35 + pods * 0.4 + damp * 0.25
    normal = normal_from_height(height, strength=4.0)
    
    return to_image(color), to_image(normal)

def generate_water_normal(size=512):
    print("  Generating water normal v2...")
    
    waves1 = wave_interference(size, size, num_sources=5, seed=60)
    waves2 = wave_interference(size, size, num_sources=4, seed=61)
    waves3 = fbm(size, size, scale=0.015, octaves=5, seed=62)
    
    height = waves1 * 0.35 + waves2 * 0.30 + waves3 * 0.35
    height = detail_overlay(height, 0.2, seed=63)
    normal = normal_from_height(height, strength=1.2)
    
    return to_image(normal)

def generate_water_caustics(size=512):
    print("  Generating caustics v2...")
    
    caustics = wave_interference(size, size, num_sources=8, seed=70)
    caustics = np.power(caustics, 4)  # Sharpen more
    
    # Add detail
    detail = fbm(size, size, scale=0.05, octaves=4, seed=71)
    caustics = caustics * 0.7 + detail * 0.3
    
    color = np.zeros((size, size, 3))
    blue = np.array([0.10, 0.40, 0.60])
    bright = np.array([0.60, 0.88, 0.95])
    
    for i in range(3):
        color[:, :, i] = blue[i] + (bright[i] - blue[i]) * caustics
    
    return to_image(color)

def generate_creature_skin(size=512, pattern="reptile"):
    print(f"  Generating {pattern} skin v2...")
    
    if pattern == "reptile":
        scales = cellular(size, size, scale=1.8, seed=80)
        scale_mask = np.clip((scales - 0.4) * 2.0, 0, 1)
        
        base = fbm(size, size, scale=0.008, octaves=4, seed=81)
        
        color = color_gradient(base, [
            (0.0,  0.10, 0.30, 0.10),
            (0.35, 0.22, 0.48, 0.16),
            (0.6,  0.35, 0.58, 0.24),
            (0.8,  0.48, 0.68, 0.32),
            (1.0,  0.58, 0.75, 0.40),
        ])
        
        # Scale ridge highlights
        highlight = np.array([0.70, 0.82, 0.45])
        color = color * (1 - scale_mask[:, :, np.newaxis] * 0.4) + highlight * scale_mask[:, :, np.newaxis] * 0.4
        
        # Shadow between scales
        shadow = np.where(scales < 0.45, 0.2, 0.0)
        color *= (1 - shadow[:, :, np.newaxis])
        
    elif pattern == "mammal":
        fur = fbm(size, size, scale=0.025, octaves=7, seed=90)
        fur2 = fbm(size, size, scale=0.06, octaves=4, seed=91)
        
        terrain_val = fur * 0.6 + fur2 * 0.4
        
        color = color_gradient(terrain_val, [
            (0.0,  0.32, 0.20, 0.10),   # Dark brown
            (0.25, 0.45, 0.30, 0.15),   # Brown
            (0.5,  0.58, 0.42, 0.22),   # Tan
            (0.75, 0.70, 0.58, 0.32),   # Cream
            (1.0,  0.82, 0.72, 0.45),   # Light
        ])
        
    elif pattern == "predator":
        base = fbm(size, size, scale=0.008, octaves=3, seed=100)
        stripes = np.sin(base * 30 + fbm(size, size, scale=0.03, octaves=2, seed=101) * 3)
        stripes = (stripes + 1) / 2
        
        # Sharpen stripes
        stripe_mask = np.clip((stripes - 0.5) * 3.0, 0, 1)
        
        dark = np.array([0.12, 0.08, 0.06])
        mid = np.array([0.25, 0.15, 0.10])
        orange = np.array([0.75, 0.38, 0.12])
        
        color = np.zeros((size, size, 3))
        for i in range(3):
            color[:, :, i] = dark[i] * (1 - stripe_mask) * 0.3 + mid[i] * (1 - stripe_mask) * 0.7 + orange[i] * stripe_mask
        
        # Belly lighter
        y_grad = np.linspace(0, 1, size)
        belly_mask = np.where(y_grad[:, np.newaxis] > 0.7, 0.3, 0.0)
        belly_color = np.array([0.55, 0.42, 0.28])
        color = color * (1 - belly_mask[:, :, np.newaxis]) + belly_color * belly_mask[:, :, np.newaxis]
        
    else:  # alien
        try:
            from scipy.signal import convolve2d
            # Reaction-diffusion
            rng_local = np.random.default_rng(110)
            A = np.ones((size, size))
            B = np.zeros((size, size))
            for _ in range(25):
                cx = rng_local.integers(5, size - 5)
                cy = rng_local.integers(5, size - 5)
                r = rng_local.integers(3, 10)
                yy, xx = np.ogrid[-r:r, -r:r]
                mask = xx**2 + yy**2 <= r**2
                yslice = slice(max(0, cy - r), min(size, cy + r))
                xslice = slice(max(0, cx - r), min(size, cx + r))
                m_h = yslice.stop - yslice.start
                m_w = xslice.stop - xslice.start
                B[yslice, xslice][mask[:m_h, :m_w]] = 1.0
            
            kernel = np.array([[0.05, 0.2, 0.05],
                               [0.2, -1.0, 0.2],
                               [0.05, 0.2, 0.05]])
            
            for _ in range(4000):
                LA = convolve2d(A, kernel, mode='same', boundary='wrap')
                LB = convolve2d(B, kernel, mode='same', boundary='wrap')
                reaction = A * B * B
                A += 1.0 * LA - reaction + 0.055 * (1 - A)
                B += 0.5 * LB + reaction - (0.062 + 0.055) * B
                A = np.clip(A, 0, 1)
                B = np.clip(B, 0, 1)
            
            rd = B
            rd = (rd - rd.min()) / (rd.max() - rd.min() + 1e-6)
        except:
            rd = fbm(size, size, scale=0.02, octaves=5, seed=110)
        
        color = color_gradient(rd, [
            (0.0,  0.25, 0.05, 0.30),   # Deep purple
            (0.3,  0.10, 0.35, 0.40),   # Teal
            (0.6,  0.15, 0.55, 0.50),   # Cyan-green
            (0.8,  0.45, 0.75, 0.55),   # Pale green
            (1.0,  0.65, 0.88, 0.72),   # Glow
        ])
    
    color = detail_overlay(color, 0.08, seed=120)
    return to_image(color)

def generate_bark(size=512):
    print("  Generating bark v2...")
    
    x = np.linspace(0, 1, size)
    y = np.linspace(0, 1, size)
    xv, yv = np.meshgrid(x, y)
    
    # Vertical grooves with warping
    groove_warp = fbm(size, size, scale=0.008, octaves=3, seed=120) * 0.5
    grooves = np.sin((yv + groove_warp) * 50 + fbm(size, size, scale=0.02, octaves=3, seed=121) * 4)
    grooves = (grooves + 1) / 2
    
    surface = fbm(size, size, scale=0.015, octaves=5, seed=122)
    
    # Lichen
    lichen = fbm(size, size, scale=0.006, octaves=4, seed=123)
    lichen_mask = np.where((lichen > 0.75) & (surface > 0.35), 1.0, 0.0)
    
    terrain_val = grooves * 0.55 + surface * 0.45
    
    color = color_gradient(terrain_val, [
        (0.0,  0.15, 0.10, 0.06),   # Deep shadow
        (0.3,  0.28, 0.20, 0.12),   # Dark bark
        (0.5,  0.40, 0.30, 0.18),   # Mid
        (0.7,  0.52, 0.40, 0.24),   # Light
        (0.85, 0.62, 0.50, 0.30),   # Weathered
        (1.0,  0.72, 0.60, 0.38),   # Highlight
    ])
    
    lichen_color = np.array([0.52, 0.62, 0.30])
    color = color * (1 - lichen_mask[:, :, np.newaxis]) + lichen_color * lichen_mask[:, :, np.newaxis]
    
    color = detail_overlay(color, 0.1, seed=124)
    
    height = grooves * 0.5 + surface * 0.3 + lichen * 0.2
    normal = normal_from_height(height, strength=6.0)
    
    return to_image(color), to_image(normal)

def generate_leaf_atlas(size=512):
    print("  Generating leaf atlas v2...")
    
    grid = 4
    cell = size // grid
    atlas = np.zeros((size, size, 3))
    
    for gy in range(grid):
        for gx in range(grid):
            seed = 200 + gy * grid + gx
            base = fbm(cell, cell, scale=0.025, octaves=5, seed=seed)
            
            # Veins
            x = np.linspace(0, 1, cell)
            y = np.linspace(0, 1, cell)
            xv, yv = np.meshgrid(x, y)
            
            center_vein = np.exp(-((xv - 0.5) ** 2) * 100)
            branches = np.abs(np.sin(yv * 25 + fbm(cell, cell, scale=0.04, seed=seed + 1) * 4))
            branches = np.exp(-branches * 4)
            veins = center_vein * 0.6 + branches * 0.4
            
            # Color per cell
            hue_shift = (gy * grid + gx) / (grid * grid)
            
            palettes = [
                [(0.06, 0.22, 0.05), (0.18, 0.50, 0.10), (0.35, 0.68, 0.18)],   # forest
                [(0.10, 0.30, 0.12), (0.25, 0.55, 0.25), (0.42, 0.72, 0.38)],   # lush
                [(0.20, 0.35, 0.08), (0.48, 0.62, 0.18), (0.65, 0.78, 0.28)],   # golden
                [(0.08, 0.28, 0.18), (0.20, 0.52, 0.38), (0.38, 0.72, 0.52)],   # teal
                [(0.25, 0.35, 0.08), (0.50, 0.60, 0.20), (0.68, 0.80, 0.35)],   # yellow-green
                [(0.12, 0.25, 0.12), (0.30, 0.50, 0.28), (0.48, 0.70, 0.42)],   # sage
                [(0.15, 0.32, 0.08), (0.38, 0.58, 0.18), (0.55, 0.75, 0.30)],   # olive
                [(0.10, 0.28, 0.15), (0.28, 0.52, 0.32), (0.45, 0.70, 0.48)],   # mint
            ]
            
            pal_idx = int(hue_shift * len(palettes)) % len(palettes)
            dark, mid, light = palettes[pal_idx]
            
            cell_color = np.zeros((cell, cell, 3))
            cell_color[base < 0.35] = dark
            cell_color[(base >= 0.35) & (base < 0.7)] = mid
            cell_color[base >= 0.7] = light
            
            # Darken veins
            cell_color *= (1 - veins[:, :, np.newaxis] * 0.35)
            
            # Subtle color noise
            noise = fbm(cell, cell, scale=0.08, octaves=3, seed=seed + 2)
            cell_color += (noise - 0.5)[:, :, np.newaxis] * 0.05
            cell_color = np.clip(cell_color, 0, 1)
            
            y0, y1 = gy * cell, (gy + 1) * cell
            x0, x1 = gx * cell, (gx + 1) * cell
            atlas[y0:y1, x0:x1] = cell_color
    
    return to_image(atlas)

def generate_sky(size=256):
    print("  Generating sky v2...")
    
    gradient = np.zeros((size, size, 3))
    for y in range(size):
        t = y / size
        
        horizon = np.array([0.75, 0.62, 0.42])
        low = np.array([0.45, 0.58, 0.78])
        mid = np.array([0.25, 0.42, 0.72])
        zenith = np.array([0.08, 0.18, 0.48])
        
        if t < 0.15:
            color = horizon * (1 - t / 0.15) + low * (t / 0.15)
        elif t < 0.4:
            color = low * (1 - (t - 0.15) / 0.25) + mid * ((t - 0.15) / 0.25)
        elif t < 0.7:
            color = mid * (1 - (t - 0.4) / 0.3) + zenith * ((t - 0.4) / 0.3)
        else:
            color = zenith
        
        gradient[y, :] = color
    
    # Clouds
    clouds = fbm(size, size, scale=0.004, octaves=5, seed=150)
    cloud_mask = np.where(clouds > 0.55, (clouds - 0.55) * 0.4, 0)
    gradient[:, :, 0] += cloud_mask
    gradient[:, :, 1] += cloud_mask * 0.9
    gradient[:, :, 2] += cloud_mask * 0.8
    
    # Sun glow at top-right
    for y in range(size):
        for x in range(size):
            dx = x - size * 0.7
            dy = y - size * 0.2
            dist = math.sqrt(dx*dx + dy*dy) / size
            glow = max(0, 1 - dist * 3) * 0.15
            gradient[y, x] += np.array([0.9, 0.85, 0.6]) * glow
    
    gradient = np.clip(gradient, 0, 1)
    return to_image(gradient)

def generate_particle(size=64):
    print("  Generating particle...")
    
    x = np.linspace(-1, 1, size)
    y = np.linspace(-1, 1, size)
    xv, yv = np.meshgrid(x, y)
    
    dist = np.sqrt(xv**2 + yv**2)
    alpha = np.exp(-dist**2 * 5)
    
    color = np.zeros((size, size, 4))
    color[:, :, 0] = 1.0
    color[:, :, 1] = 0.92
    color[:, :, 2] = 0.75
    color[:, :, 3] = alpha
    
    return to_image(color)

# ─── Main ──────────────────────────────────────────────────────────────────

def generate_all():
    print("=" * 60)
    print("EVOLUTION ASSET FORGE v2 — Enhanced Procedural Textures")
    print("=" * 60)
    
    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    
    print("\n[Terrain]")
    td = ASSETS_DIR / "terrain"
    td.mkdir(exist_ok=True)
    for name, gen in [("grass", generate_grass), ("dirt", generate_dirt),
                      ("rock", generate_rock), ("sand", generate_sand),
                      ("snow", generate_snow), ("moss", generate_moss)]:
        albedo, normal = gen(size=512)
        albedo.save(td / f"{name}_albedo.png")
        normal.save(td / f"{name}_normal.png")
        print(f"    {name}_albedo.png, {name}_normal.png")
    
    print("\n[Water]")
    wd = ASSETS_DIR / "water"
    wd.mkdir(exist_ok=True)
    generate_water_normal(512).save(wd / "water_normal.png")
    generate_water_caustics(512).save(wd / "water_caustics.png")
    print("    water_normal.png, water_caustics.png")
    
    print("\n[Creatures]")
    cd = ASSETS_DIR / "creatures"
    cd.mkdir(exist_ok=True)
    for p in ["reptile", "mammal", "predator", "alien"]:
        generate_creature_skin(256, p).save(cd / f"skin_{p}.png")
        print(f"    skin_{p}.png")
    
    print("\n[Plants]")
    pd = ASSETS_DIR / "plants"
    pd.mkdir(exist_ok=True)
    bark_albedo, bark_normal = generate_bark(512)
    bark_albedo.save(pd / "bark_albedo.png")
    bark_normal.save(pd / "bark_normal.png")
    generate_leaf_atlas(512).save(pd / "leaf_atlas.png")
    print("    bark_albedo.png, bark_normal.png, leaf_atlas.png")
    
    print("\n[Environment]")
    ed = ASSETS_DIR / "environment"
    ed.mkdir(exist_ok=True)
    generate_sky(256).save(ed / "sky_gradient.png")
    generate_particle(64).save(ed / "particle_glow.png")
    print("    sky_gradient.png, particle_glow.png")
    
    print("\n" + "=" * 60)
    print("Done! Assets written to:", ASSETS_DIR)
    print("=" * 60)

if __name__ == "__main__":
    generate_all()
