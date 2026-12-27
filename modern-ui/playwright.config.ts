import {defineConfig} from '@playwright/test'
export default defineConfig({testDir:'./tests',fullyParallel:true,retries:0,workers:2,reporter:'list',use:{baseURL:'http://127.0.0.1:4173',viewport:{width:1440,height:900},headless:true},webServer:{command:'npm run preview',url:'http://127.0.0.1:4173/modern/',reuseExistingServer:!process.env.CI,timeout:30000}})
