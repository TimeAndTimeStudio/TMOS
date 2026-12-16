import lifecycle from './app-process.cjs';

export const getAppServices = lifecycle.getAppServices;
export const planStopApp = lifecycle.planStopApp;
export const planCloseWindow = lifecycle.planCloseWindow;
export const executeStopPlan = lifecycle.executeStopPlan;
