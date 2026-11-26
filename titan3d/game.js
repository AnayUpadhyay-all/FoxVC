/**
 * FoxVC 0.7.1 Titan • 3D Warp Flight Arena Engine (game.js)
 * Ultra-fast 60-144 FPS 3D perspective projection and space combat runtime.
 */

(function () {
    'use strict';

    const canvas = document.getElementById('gameCanvas');
    const ctx = canvas.getContext('2d');

    // HUD Elements
    const fpsDisplay = document.getElementById('fpsDisplay');
    const speedDisplay = document.getElementById('speedDisplay');
    const scoreDisplay = document.getElementById('scoreDisplay');
    const killsDisplay = document.getElementById('killsDisplay');
    const shieldFill = document.getElementById('shieldFill');
    const shieldPct = document.getElementById('shieldPct');
    const startModal = document.getElementById('startModal');
    const startBtn = document.getElementById('startBtn');

    let width = 0, height = 0, cx = 0, cy = 0;

    function resize() {
        width = canvas.width = window.innerWidth;
        height = canvas.height = window.innerHeight;
        cx = width / 2;
        cy = height / 2;
    }
    window.addEventListener('resize', resize);
    resize();

    // ============================================================================
    // 1. Procedural Web Audio Synthesizer (Zero asset loading latency)
    // ============================================================================
    let audioCtx = null;

    function initAudio() {
        if (!audioCtx) {
            audioCtx = new (window.AudioContext || window.webkitAudioContext)();
        }
        if (audioCtx.state === 'suspended') {
            audioCtx.resume();
        }
    }

    function playLaserSound() {
        if (!audioCtx) return;
        try {
            const osc = audioCtx.createOscillator();
            const gain = audioCtx.createGain();
            osc.type = 'sawtooth';
            osc.frequency.setValueAtTime(880, audioCtx.currentTime);
            osc.frequency.exponentialRampToValueAtTime(110, audioCtx.currentTime + 0.12);

            gain.gain.setValueAtTime(0.15, audioCtx.currentTime);
            gain.gain.exponentialRampToValueAtTime(0.01, audioCtx.currentTime + 0.12);

            osc.connect(gain);
            gain.connect(audioCtx.destination);

            osc.start();
            osc.stop(audioCtx.currentTime + 0.12);
        } catch (e) {}
    }

    function playExplosionSound() {
        if (!audioCtx) return;
        try {
            const bufferSize = audioCtx.sampleRate * 0.35;
            const buffer = audioCtx.createBuffer(1, bufferSize, audioCtx.sampleRate);
            const data = buffer.getChannelData(0);
            for (let i = 0; i < bufferSize; i++) {
                data[i] = Math.random() * 2 - 1;
            }

            const noise = audioCtx.createBufferSource();
            noise.buffer = buffer;

            const filter = audioCtx.createBiquadFilter();
            filter.type = 'lowpass';
            filter.frequency.setValueAtTime(600, audioCtx.currentTime);
            filter.frequency.linearRampToValueAtTime(50, audioCtx.currentTime + 0.35);

            const gain = audioCtx.createGain();
            gain.gain.setValueAtTime(0.3, audioCtx.currentTime);
            gain.gain.exponentialRampToValueAtTime(0.01, audioCtx.currentTime + 0.35);

            noise.connect(filter);
            filter.connect(gain);
            gain.connect(audioCtx.destination);

            noise.start();
        } catch (e) {}
    }

    // ============================================================================
    // 2. 3D Math & Perspective Projection Engine (FoxVC Native 3D Formula)
    // ============================================================================
    const FOV = 450;
    const MAX_DEPTH = 3000;

    function project3D(x, y, z) {
        if (z <= 10) return null;
        const scale = FOV / z;
        return {
            x: cx + x * scale,
            y: cy + y * scale,
            scale: scale,
            depth: z
        };
    }

    // ============================================================================
    // 3. Game State & Objects
    // ============================================================================
    let isRunning = false;
    let score = 0;
    let kills = 0;
    let shield = 100;
    let warpSpeed = 1.0;
    let targetSpeed = 1.0;

    // Player Flight Coordinates
    let shipX = 0, shipY = 120;
    let targetShipX = 0, targetShipY = 120;
    let shipRoll = 0;

    // 3D Starfield
    const NUM_STARS = 650;
    const stars = [];
    for (let i = 0; i < NUM_STARS; i++) {
        stars.push({
            x: (Math.random() - 0.5) * 4000,
            y: (Math.random() - 0.5) * 4000,
            z: Math.random() * MAX_DEPTH,
            size: Math.random() * 1.5 + 0.5
        });
    }

    // 3D Asteroids
    const asteroids = [];
    const asteroidShape = [
        [-1, -1, -1], [1, -1, -1], [1, 1, -1], [-1, 1, -1],
        [-1, -1,  1], [1, -1,  1], [1, 1,  1], [-1, 1,  1]
    ];
    const asteroidEdges = [
        [0, 1], [1, 2], [2, 3], [3, 0],
        [4, 5], [5, 6], [6, 7], [7, 4],
        [0, 4], [1, 5], [2, 6], [3, 7]
    ];

    function spawnAsteroid() {
        asteroids.push({
            x: (Math.random() - 0.5) * 1600,
            y: (Math.random() - 0.5) * 1200,
            z: MAX_DEPTH,
            rotX: Math.random() * Math.PI,
            rotY: Math.random() * Math.PI,
            rotZ: Math.random() * Math.PI,
            speedRotX: (Math.random() - 0.5) * 0.04,
            speedRotY: (Math.random() - 0.5) * 0.04,
            speedRotZ: (Math.random() - 0.5) * 0.04,
            radius: Math.random() * 35 + 30,
            hp: 2
        });
    }

    // 3D Enemy Raider Ships
    const enemies = [];
    function spawnEnemy() {
        enemies.push({
            x: (Math.random() - 0.5) * 1400,
            y: (Math.random() - 0.5) * 1000,
            z: MAX_DEPTH,
            vx: (Math.random() - 0.5) * 4,
            vy: (Math.random() - 0.5) * 4,
            hp: 3,
            radius: 40
        });
    }

    // Player Lasers & Debris Particles
    const lasers = [];
    const particles = [];

    function shootLaser() {
        if (!isRunning) return;
        playLaserSound();
        // Left & Right dual plasma cannons
        lasers.push({ x: shipX - 25, y: shipY, z: 80, speed: 120 });
        lasers.push({ x: shipX + 25, y: shipY, z: 80, speed: 120 });
    }

    function createExplosion(x, y, z, color) {
        playExplosionSound();
        for (let i = 0; i < 28; i++) {
            particles.push({
                x: x, y: y, z: z,
                vx: (Math.random() - 0.5) * 20,
                vy: (Math.random() - 0.5) * 20,
                vz: (Math.random() - 0.5) * 20,
                life: 1.0,
                color: color || '#ff7a00'
            });
        }
    }

    // ============================================================================
    // 4. Input Listeners (Mouse & Keyboard)
    // ============================================================================
    const keys = {};

    window.addEventListener('keydown', (e) => {
        keys[e.code] = true;
        if (e.code === 'Space') {
            shootLaser();
            e.preventDefault();
        }
        if (e.code === 'ShiftLeft' || e.code === 'ShiftRight') {
            targetSpeed = 3.0; // Hyper-Warp
        }
    });

    window.addEventListener('keyup', (e) => {
        keys[e.code] = false;
        if (e.code === 'ShiftLeft' || e.code === 'ShiftRight') {
            targetSpeed = 1.0;
        }
    });

    window.addEventListener('mousemove', (e) => {
        const nx = (e.clientX - cx) / cx;
        const ny = (e.clientY - cy) / cy;
        targetShipX = nx * 380;
        targetShipY = ny * 280;
    });

    window.addEventListener('mousedown', (e) => {
        if (e.button === 0) shootLaser();
    });

    // ============================================================================
    // 5. Main 60-144 FPS 3D Render Loop
    // ============================================================================
    let lastTime = performance.now();
    let frameCount = 0;
    let fpsTimer = 0;

    function renderLoop(now) {
        requestAnimationFrame(renderLoop);

        const dt = Math.min((now - lastTime) / 1000, 0.1);
        lastTime = now;

        // FPS Calculation
        frameCount++;
        fpsTimer += dt;
        if (fpsTimer >= 0.5) {
            const currentFps = Math.round(frameCount / fpsTimer);
            fpsDisplay.textContent = currentFps + " FPS";
            frameCount = 0;
            fpsTimer = 0;
        }

        if (!isRunning) return;

        // Smooth speed transition
        warpSpeed += (targetSpeed - warpSpeed) * 0.08;
        speedDisplay.textContent = warpSpeed.toFixed(1) + "x";

        // Keyboard ship steering
        const moveSpeed = 400 * dt;
        if (keys['KeyA'] || keys['ArrowLeft']) targetShipX -= moveSpeed;
        if (keys['KeyD'] || keys['ArrowRight']) targetShipX += moveSpeed;
        if (keys['KeyW'] || keys['ArrowUp']) targetShipY -= moveSpeed;
        if (keys['KeyS'] || keys['ArrowDown']) targetShipY += moveSpeed;

        // Smooth ship positioning & roll
        const dx = targetShipX - shipX;
        shipX += dx * 0.12;
        shipY += (targetShipY - shipY) * 0.12;
        shipRoll += ((-dx * 0.08) - shipRoll) * 0.15;

        // Clear Background with Deep Cosmic Gradient
        ctx.fillStyle = '#030206';
        ctx.fillRect(0, 0, width, height);

        // --- 1. Render 3D Starfield ---
        ctx.fillStyle = '#ffffff';
        const starSpeed = 800 * warpSpeed * dt;

        for (let i = 0; i < stars.length; i++) {
            const s = stars[i];
            s.z -= starSpeed;
            if (s.z <= 10) {
                s.z = MAX_DEPTH;
                s.x = (Math.random() - 0.5) * 4000;
                s.y = (Math.random() - 0.5) * 4000;
            }

            const p = project3D(s.x - shipX * 0.3, s.y - shipY * 0.3, s.z);
            if (p && p.x >= 0 && p.x <= width && p.y >= 0 && p.y <= height) {
                const brightness = Math.min(1.0, 1.2 - (p.depth / MAX_DEPTH));
                ctx.fillStyle = `rgba(200, 230, 255, ${brightness})`;

                // Star warp trail
                if (warpSpeed > 1.5) {
                    const prevP = project3D(s.x - shipX * 0.3, s.y - shipY * 0.3, s.z + starSpeed * 1.5);
                    if (prevP) {
                        ctx.beginPath();
                        ctx.moveTo(prevP.x, prevP.y);
                        ctx.lineTo(p.x, p.y);
                        ctx.strokeStyle = `rgba(56, 189, 248, ${brightness * 0.7})`;
                        ctx.lineWidth = s.size * p.scale * 1.2;
                        ctx.stroke();
                    }
                } else {
                    ctx.beginPath();
                    ctx.arc(p.x, p.y, Math.max(1, s.size * p.scale), 0, Math.PI * 2);
                    ctx.fill();
                }
            }
        }

        // --- 2. Update & Render 3D Asteroids ---
        if (Math.random() < 0.035 && asteroids.length < 14) spawnAsteroid();

        for (let i = asteroids.length - 1; i >= 0; i--) {
            const ast = asteroids[i];
            ast.z -= 450 * warpSpeed * dt;
            ast.rotX += ast.speedRotX;
            ast.rotY += ast.speedRotY;
            ast.rotZ += ast.speedRotZ;

            if (ast.z <= 20) {
                // Check player collision
                const dist = Math.hypot(ast.x - shipX, ast.y - shipY);
                if (dist < ast.radius + 35) {
                    shield = Math.max(0, shield - 25);
                    createExplosion(ast.x, ast.y, 40, '#ef4444');
                    shieldFill.style.width = shield + '%';
                    shieldPct.textContent = shield + '%';
                    if (shield <= 0) gameOver();
                }
                asteroids.splice(i, 1);
                continue;
            }

            // Transform & Project 3D Asteroid Vertices
            const pCenter = project3D(ast.x - shipX * 0.6, ast.y - shipY * 0.6, ast.z);
            if (!pCenter) continue;

            const projVerts = [];
            for (let v = 0; v < asteroidShape.length; v++) {
                let [vx, vy, vz] = asteroidShape[v];
                vx *= ast.radius; vy *= ast.radius; vz *= ast.radius;

                // 3D Euler Rotations
                const x1 = vx * Math.cos(ast.rotY) - vz * Math.sin(ast.rotY);
                const z1 = vx * Math.sin(ast.rotY) + vz * Math.cos(ast.rotY);
                const y1 = vy * Math.cos(ast.rotX) - z1 * Math.sin(ast.rotX);
                const z2 = vy * Math.sin(ast.rotX) + z1 * Math.cos(ast.rotX);

                const pt = project3D(ast.x - shipX * 0.6 + x1, ast.y - shipY * 0.6 + y1, ast.z + z2);
                projVerts.push(pt);
            }

            // Draw Wireframe Edges
            ctx.strokeStyle = ast.z < 600 ? '#ff7a00' : '#854d0e';
            ctx.lineWidth = Math.max(1, 3.5 * pCenter.scale);

            for (let e = 0; e < asteroidEdges.length; e++) {
                const [i1, i2] = asteroidEdges[e];
                const p1 = projVerts[i1];
                const p2 = projVerts[i2];
                if (p1 && p2) {
                    ctx.beginPath();
                    ctx.moveTo(p1.x, p1.y);
                    ctx.lineTo(p2.x, p2.y);
                    ctx.stroke();
                }
            }
        }

        // --- 3. Update & Render Enemy Raider Ships ---
        if (Math.random() < 0.02 && enemies.length < 8) spawnEnemy();

        for (let i = enemies.length - 1; i >= 0; i--) {
            const en = enemies[i];
            en.z -= 550 * warpSpeed * dt;
            en.x += en.vx;
            en.y += en.vy;

            if (en.z <= 25) {
                enemies.splice(i, 1);
                continue;
            }

            const p = project3D(en.x - shipX * 0.6, en.y - shipY * 0.6, en.z);
            if (p) {
                const sz = en.radius * p.scale;
                ctx.beginPath();
                ctx.moveTo(p.x, p.y - sz);
                ctx.lineTo(p.x - sz * 1.2, p.y + sz * 0.8);
                ctx.lineTo(p.x, p.y + sz * 0.3);
                ctx.lineTo(p.x + sz * 1.2, p.y + sz * 0.8);
                ctx.closePath();
                ctx.strokeStyle = '#ef4444';
                ctx.fillStyle = 'rgba(239, 68, 68, 0.25)';
                ctx.lineWidth = Math.max(1.5, 4 * p.scale);
                ctx.shadowColor = '#ef4444';
                ctx.shadowBlur = 10;
                ctx.fill();
                ctx.stroke();
                ctx.shadowBlur = 0;
            }
        }

        // --- 4. Update & Render Lasers ---
        for (let i = lasers.length - 1; i >= 0; i--) {
            const l = lasers[i];
            l.z += l.speed * 20 * dt;

            // Check collision with asteroids
            let hit = false;
            for (let j = asteroids.length - 1; j >= 0; j--) {
                const ast = asteroids[j];
                const dz = Math.abs(ast.z - l.z);
                if (dz < 80) {
                    const dist = Math.hypot(ast.x - shipX * 0.6 - l.x, ast.y - shipY * 0.6 - l.y);
                    if (dist < ast.radius * 1.2) {
                        createExplosion(ast.x - shipX * 0.6, ast.y - shipY * 0.6, ast.z, '#ff7a00');
                        asteroids.splice(j, 1);
                        hit = true;
                        score += 50;
                        scoreDisplay.textContent = score;
                        break;
                    }
                }
            }

            // Check collision with enemies
            if (!hit) {
                for (let k = enemies.length - 1; k >= 0; k--) {
                    const en = enemies[k];
                    const dz = Math.abs(en.z - l.z);
                    if (dz < 80) {
                        const dist = Math.hypot(en.x - shipX * 0.6 - l.x, en.y - shipY * 0.6 - l.y);
                        if (dist < en.radius * 1.5) {
                            createExplosion(en.x - shipX * 0.6, en.y - shipY * 0.6, en.z, '#38bdf8');
                            enemies.splice(k, 1);
                            hit = true;
                            score += 150;
                            kills += 1;
                            scoreDisplay.textContent = score;
                            killsDisplay.textContent = kills;
                            break;
                        }
                    }
                }
            }

            if (hit || l.z >= MAX_DEPTH) {
                lasers.splice(i, 1);
                continue;
            }

            // Draw 3D Laser Beam
            const p1 = project3D(l.x, l.y, l.z);
            const p2 = project3D(l.x, l.y, l.z + 120);
            if (p1 && p2) {
                ctx.beginPath();
                ctx.moveTo(p1.x, p1.y);
                ctx.lineTo(p2.x, p2.y);
                ctx.strokeStyle = '#38bdf8';
                ctx.lineWidth = Math.max(2, 6 * p1.scale);
                ctx.shadowColor = '#38bdf8';
                ctx.shadowBlur = 12;
                ctx.stroke();
                ctx.shadowBlur = 0;
            }
        }

        // --- 5. Update & Render Explosions Particles ---
        for (let i = particles.length - 1; i >= 0; i--) {
            const pt = particles[i];
            pt.x += pt.vx;
            pt.y += pt.vy;
            pt.z += pt.vz;
            pt.life -= dt * 2.2;

            if (pt.life <= 0) {
                particles.splice(i, 1);
                continue;
            }

            const p = project3D(pt.x, pt.y, pt.z);
            if (p) {
                ctx.beginPath();
                ctx.arc(p.x, p.y, Math.max(1, 3 * p.scale), 0, Math.PI * 2);
                ctx.fillStyle = pt.color;
                ctx.globalAlpha = Math.max(0, pt.life);
                ctx.fill();
                ctx.globalAlpha = 1.0;
            }
        }

        // --- 6. Render 3D Player Starfighter in Cockpit / Chase View ---
        renderPlayerShip();
    }

    function renderPlayerShip() {
        ctx.save();
        ctx.translate(cx + shipX * 0.4, cy + shipY * 0.4 + 140);
        ctx.rotate(shipRoll);

        // Futuristic 3D Cyber-Ship Wireframe
        ctx.strokeStyle = '#ff7a00';
        ctx.lineWidth = 2.5;
        ctx.shadowColor = '#ff7a00';
        ctx.shadowBlur = 15;

        // Cockpit & Wings
        ctx.beginPath();
        ctx.moveTo(0, -35);           // Nose
        ctx.lineTo(-45, 25);          // Left Wing
        ctx.lineTo(-20, 20);          // Left Body
        ctx.lineTo(0, 30);            // Engine Center
        ctx.lineTo(20, 20);           // Right Body
        ctx.lineTo(45, 25);           // Right Wing
        ctx.closePath();
        ctx.fillStyle = 'rgba(255, 122, 0, 0.15)';
        ctx.fill();
        ctx.stroke();

        // Canopy
        ctx.beginPath();
        ctx.moveTo(0, -20);
        ctx.lineTo(-8, 5);
        ctx.lineTo(8, 5);
        ctx.closePath();
        ctx.fillStyle = '#38bdf8';
        ctx.fill();

        // Engine Plasma Thruster Flame
        const thrusterLen = 20 + Math.random() * 25 * warpSpeed;
        ctx.beginPath();
        ctx.moveTo(-10, 25);
        ctx.lineTo(0, 25 + thrusterLen);
        ctx.lineTo(10, 25);
        ctx.strokeStyle = '#38bdf8';
        ctx.lineWidth = 3;
        ctx.stroke();

        ctx.restore();
    }

    function gameOver() {
        isRunning = false;
        startModal.style.display = 'block';
        startModal.querySelector('h1').textContent = '💀 FLIGHT TERMINATED';
        startModal.querySelector('p').innerHTML = `
            Your ship was destroyed in deep space.<br/>
            Final Score: <strong>${score}</strong> | Enemies Destroyed: <strong>${kills}</strong>
        `;
        startBtn.textContent = '🔄 RE-ENGAGE FLIGHT';
    }

    startBtn.addEventListener('click', () => {
        initAudio();
        startModal.style.display = 'none';
        score = 0;
        kills = 0;
        shield = 100;
        warpSpeed = 1.0;
        targetSpeed = 1.0;
        scoreDisplay.textContent = '0';
        killsDisplay.textContent = '0';
        shieldFill.style.width = '100%';
        shieldPct.textContent = '100%';
        asteroids.length = 0;
        enemies.length = 0;
        lasers.length = 0;
        particles.length = 0;
        isRunning = true;
    });

    requestAnimationFrame(renderLoop);
})();
