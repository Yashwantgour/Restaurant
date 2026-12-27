import {test,expect} from '@playwright/test'

test('cached Owner role cannot mount React workspace when server says Waiter',async({page})=>{
 await page.route('**/api/v1/auth/login',r=>r.fulfill({json:{accessToken:'qa-token',user:{name:'QA Staff'},memberships:[{restaurantId:1,status:'ACTIVE',role:'OWNER'}]}}))
 await page.route('**/api/v1/restaurants/current',r=>r.fulfill({json:{tenantContext:{restaurantId:1,role:'WAITER',permissions:['menu.read']}}}))
 await page.goto('/modern/')
 await page.getByLabel('Email').fill('qa@example.test');await page.getByLabel('Password').fill('qa-password')
 await page.getByRole('button',{name:'Sign in',exact:true}).click()
 await expect(page.getByRole('alert')).toContainText('Workspace access denied')
 await expect(page.getByRole('heading',{name:'Overview',exact:true})).toHaveCount(0)
})
