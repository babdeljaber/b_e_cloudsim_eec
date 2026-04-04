//
//  Scheduler.cpp
//  CloudSim
//
//  Created by ELMOOTAZBELLAH ELNOZAHY on 10/20/24.
//

#include "Scheduler.hpp"

// static bool migrating = false;
// static unsigned active_machines = 16;
static const VMId_t NO_VM = 0xFFFFFFFFu; // placeholder, no VM yet 

void Scheduler::Init() {
    // Find the parameters of the clusters
    // Get the total number of machines
    // For each machine:
    //      Get the type of the machine
    //      Get the memory of the machine
    //      Get the number of CPUs
    //      Get if there is a GPU or not
    // 
    // SimOutput("Scheduler::Init(): Total number of machines is " + to_string(Machine_GetTotal()), 3);
    // SimOutput("Scheduler::Init(): Initializing scheduler", 1);
    // for(unsigned i = 0; i < active_machines; i++)
    //     vms.push_back(VM_Create(LINUX, X86));
    // for(unsigned i = 0; i < active_machines; i++) {
    //     machines.push_back(MachineId_t(i));
    // }    
    // for(unsigned i = 0; i < active_machines; i++) {
    //     VM_Attach(vms[i], machines[i]);
    // }

    // bool dynamic = false;
    // if(dynamic)
    //     for(unsigned i = 0; i<4 ; i++)
    //         for(unsigned j = 0; j < 8; j++)
    //             Machine_SetCorePerformance(MachineId_t(0), j, P3);
    // // Turn off the ARM machines
    // for(unsigned i = 24; i < Machine_GetTotal(); i++)
    //     Machine_SetState(MachineId_t(i), S5);

    total_machines = Machine_GetTotal();
    
    // Initialize all machines to currently have no VMs and be in the pool that is ready to accept work.
    // In this algo, VMs and machines have a one-to-one mapping
    vm_for_machine.assign(total_machines, NO_VM);
    pool_machine.assign(total_machines, true);

    // At the start of the simulation, we bring all machines up to S0 and attach a VM of the appropriate type based on CPU line.
    for (unsigned i = 0; i < total_machines; i++) {
        MachineId_t machine_id = (MachineId_t) i;
        Machine_SetState(machine_id, S0);
        CPUType_t cpu = Machine_GetCPUType(machine_id);

        // Choose VM type based on CPU type. 
        // Allows for and ensures compatible VM types of tasks to be placed on the machines in the pool from the start
        VMType_t vm_type = LINUX;
        switch (cpu) {
            case X86: vm_type = WIN; break;
            case ARM: vm_type = LINUX; break;
            case POWER: vm_type = AIX; break;
            case RISCV:
            default: vm_type = LINUX; break;
        }

        // Create and attach VM to machine. 
        VMId_t vm = VM_Create(vm_type, cpu);
        VM_Attach(vm, machine_id);
        vm_for_machine[machine_id] = vm;

        // Set all cores to P0 to start with, so that the pool is ready for work immediately
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        for (unsigned c = 0; c < machine_info.num_cpus; c++) {
            Machine_SetCorePerformance(machine_id, c, P0);
        }
    }
    // SimOutput("Scheduler::Init(): VM ids are " + to_string(vms[0]) + " ahd " + to_string(vms[1]), 3);
}

void Scheduler::MigrationComplete(Time_t time, VMId_t vm_id) {
    // Update your data structure. The VM now can receive new tasks
}

void Scheduler::NewTask(Time_t now, TaskId_t task_id) {
    // Get the task parameters
    //  IsGPUCapable(task_id);
    //  GetMemory(task_id);
    //  RequiredVMType(task_id);
    //  RequiredSLA(task_id);
    //  RequiredCPUType(task_id);
    // Decide to attach the task to an existing VM, 
    //      vm.AddTask(taskid, Priority_T priority); or
    // Create a new VM, attach the VM to a machine
    //      VM vm(type of the VM)
    //      vm.Attach(machine_id);
    //      vm.AddTask(taskid, Priority_t priority) or
    // Turn on a machine, create a new VM, attach it to the VM, then add the task
    //
    // Turn on a machine, migrate an existing VM from a loaded machine....
    //
    // Other possibilities as desired
    // Priority_t priority = (task_id == 0 || task_id == 64)? HIGH_PRIORITY : MID_PRIORITY;
    // if(migrating) {
    //     VM_AddTask(vms[0], task_id, priority);
    // }
    // else {
    //     VM_AddTask(vms[task_id % active_machines], task_id, priority);
    // }// Skeleton code, you need to change it according to your algorithm

    // The necessary info
    const CPUType_t cpu_type = RequiredCPUType(task_id);
    const SLAType_t sla_type = RequiredSLA(task_id);
    const VMType_t vm_type = RequiredVMType(task_id);
    const unsigned task_mem = GetTaskMemory(task_id);
    const bool gpu_task = IsTaskGPUCapable(task_id);

    // Set priorities based on SLA, default to MID_PRIORITY 
    Priority_t priority = MID_PRIORITY;
    if (sla_type == SLA0) priority = HIGH_PRIORITY;
    else if (sla_type == SLA1) priority = MID_PRIORITY;
    else if (sla_type == SLA2) priority = MID_PRIORITY;
    else if (sla_type == SLA3) priority = LOW_PRIORITY;

    // Machines that are able to accept this task based on CPU type, S0 state, memory capacity, and VM type compatibility.
    std::vector<MachineId_t> candidates;
    candidates.reserve(total_machines); // reserve space to prevent reallocations

    // Filter compatible machines (CPU line, S0, enough memory, and VM type compatibility).
    for (unsigned i = 0; i < total_machines; i++) {
        MachineId_t machine_id = (MachineId_t) i;

        // Check CPU type match
        if (Machine_GetCPUType(machine_id) != cpu_type) continue;

        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        
        // Check that machine is in S0
        if (machine_info.s_state != S0) continue;

        // Check that machine has enough free memory for the task
        if (machine_info.memory_size < machine_info.memory_used + task_mem) continue;

        // Check that machine has a compatible VM
        VMId_t vm = vm_for_machine[machine_id];
        if (vm == NO_VM) continue;

        VMInfo_t vm_info = VM_GetInfo(vm);
        bool vm_ok = (vm_info.vm_type == vm_type) || vm_info.active_tasks.empty();
        if (!vm_ok) continue;

        // Made it here! That machine was a good candidate.
        candidates.push_back(machine_id);
    }

    // Prefer GPU-capable hosts if possible.

    // Check if task is able to use GPU and if there are any GPU machines in the candidate set.
    // If so, filter to just those machines.
    if (gpu_task && !candidates.empty()) {
        std::vector<MachineId_t> gpu_first;
        gpu_first.reserve(candidates.size());

        // Check all the candidates
        for (MachineId_t machine_id : candidates) {
            if (Machine_GetInfo(machine_id).gpus) {
                gpu_first.push_back(machine_id);
            } 
        }
        if (gpu_first.size() > 0) {
            // Set our candidates to be the ones that have GPUs, since we prefer those for GPU-capable tasks
            candidates = gpu_first; 
        }
    }

    // There were no available candidates, time to take some action
    if (candidates.empty()) {
        // If nothing is available right now, attempt to wake up an S5 machine for this CPU line.
        for (unsigned i = 0; i < total_machines; i++) {
            MachineId_t machine_id = (MachineId_t) i;
            if (Machine_GetCPUType(machine_id) != cpu_type) continue;
            if (Machine_GetInfo(machine_id).s_state != S5) continue;
            if (waking.count(machine_id)) continue;

            // Put the task on the machine's pending wake list and wake the machine up to S0. 
            // When the machine is ready, we'll place the task on it.
            pending_wake_task[machine_id] = task_id;
            waking.insert(machine_id);
            Machine_SetState(machine_id, S0);
            return;
        }
        SimOutput("Scheduler::NewTask(): no placement or wake for task " + std::to_string(task_id), 0);
        return;
    }

    // Pick least-loaded among machine subsets depending on SLA.
    // We bias SLA0 towards the fastest machines and SLA1 towards the slowest machines.

    // Track highest and lowest MIPS among the candidates to find the fastest and slowest machines. 
    // Do this by looking at performance[0] as an estimate of the machine's speed.
    unsigned max_perf = 0;
    unsigned min_perf = 0xFFFFFFFF;
    for (MachineId_t machine_id : candidates) {
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        if (!machine_info.performance.empty()) {
             // At P0 state (first value in performance vector)
            max_perf = std::max(max_perf, machine_info.performance[0]);
            min_perf = std::min(min_perf, machine_info.performance[0]);
        }
    }

    // Keep track of which machines were fast and slow to make the final selection based on SLA easier.
    std::vector<MachineId_t> fast;
    std::vector<MachineId_t> slow;
    fast.reserve(candidates.size());
    slow.reserve(candidates.size());

    // Look through all the valid candidates and group them into fast and slow based on their performance[0] value.
    for (MachineId_t machine_id : candidates) {
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        // Performance is 0 if its performance vector is empty, otherwise we look at the first value which corresponds to P0 state.
        unsigned perf = machine_info.performance.empty() ? 0 : machine_info.performance[0];
        if (perf == max_perf) fast.push_back(machine_id); // Matches fast MIPS, add to fast group
        if (perf == min_perf) slow.push_back(machine_id); // Matches slow MIPS, add to slow group
    }

    MachineId_t machine_id = candidates[0];                               // selected target machine for this task

    // For SLA0, we prefer the least-loaded machine among the fast machines. 
    if (sla_type == SLA0) {                                       
        // There were fast machines! We pick the least loaded among them.
        if (!fast.empty()) {
            machine_id = fast[0];                                        // start with the first fast candidate
            unsigned best_load = Machine_GetInfo(machine_id).active_tasks;
            for (size_t i = 1; i < fast.size(); i++) {
                MachineId_t machine = fast[i];
                unsigned load = Machine_GetInfo(machine).active_tasks;
                if (load < best_load || (load == best_load && machine < machine_id)) {
                    machine_id = machine;
                    best_load = load;
                }
            }
        } else {
            // There were no fast machines, so we fall back to picking the least loaded among all candidates.
            machine_id = candidates[0];
            unsigned best_load = Machine_GetInfo(machine_id).active_tasks;
            for (size_t i = 1; i < candidates.size(); i++) {
                MachineId_t machine = candidates[i];
                unsigned load = Machine_GetInfo(machine).active_tasks;
                if (load < best_load || (load == best_load && machine < machine_id)) {
                    machine_id = machine;
                    best_load = load;
                }
            }
        }
    } else if (sla_type == SLA1) {                              
        // For SLA1, we prefer the least-loaded machine among the slow machines. 
        if (!slow.empty()) {
            // We found some slow machines, so we pick the least loaded among them.
            machine_id = slow[0];                                  
            unsigned best_load = Machine_GetInfo(machine_id).active_tasks;
            for (size_t i = 1; i < slow.size(); i++) {
                MachineId_t machine = slow[i];
                unsigned load = Machine_GetInfo(machine).active_tasks;
                if (load < best_load || (load == best_load && machine < machine_id)) {
                    machine_id = machine;
                    best_load = load;
                }
            }
        } else {
            // There were no slow machines, so we fall back to picking the least loaded among all candidates.
            machine_id = candidates[0];
            unsigned best_load = Machine_GetInfo(machine_id).active_tasks;
            for (size_t i = 1; i < candidates.size(); i++) {
                MachineId_t machine = candidates[i];
                unsigned load = Machine_GetInfo(machine).active_tasks;
                if (load < best_load || (load == best_load && machine < machine_id)) {
                    machine_id = machine;
                    best_load = load;
                }
            }
        }
    } else {                  
        // For SLA2 and SLA3 just pick the least-loaded among all candidates.                                  
        machine_id = candidates[0];                                   
        unsigned best_load = Machine_GetInfo(machine_id).active_tasks;
        for (size_t i = 1; i < candidates.size(); i++) {
            MachineId_t machine = candidates[i];
            unsigned load = Machine_GetInfo(machine).active_tasks;
            if (load < best_load || (load == best_load && machine < machine_id)) {
                machine_id = machine;
                best_load = load;
            }
        }
    }

    // If the VM on that host isn't the requested VM type, we can only replace it safely
    // Checked that the VM was empty during the candidacy stage, so we can just shut it down and create a new one of the correct type.
    VMId_t vm = vm_for_machine[machine_id];
    VMInfo_t vm_info = VM_GetInfo(vm);
    if (vm_info.vm_type != vm_type) {
        VM_Shutdown(vm);
        vm = VM_Create(vm_type, Machine_GetCPUType(machine_id));
        VM_Attach(vm, machine_id);
        vm_for_machine[machine_id] = vm;
    }

    // For SLA0/1/2 tasks, boost the machine to P0 before starting the work.
    if (sla_type != SLA3) {
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, P0);
    }

    VM_AddTask(vm, task_id, priority);
    task_to_machine[task_id] = machine_id;

    VMInfo_t new_vm_info = VM_GetInfo(vm);
    MachineInfo_t new_machine_info = Machine_GetInfo(machine_id);

    // If the VM is now idle,
    if (new_vm_info.active_tasks.empty()) {
        // Set the machine to the appropriate idle P-state depending on whether it's in the pool or not, 
        // so that it's ready for new work but not wasting too much energy.
        CPUPerformance_t idle = pool_machine[machine_id] ? P0 : P3;
        for (unsigned c = 0; c < new_machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, idle);
    } else {
        // The VM is still active, so set the machine's P-state depending on the SLAs of the tasks still running on the VM.
        bool has_sla01 = false; //placeholder
        bool only_sla3 = true; //placeholder
        for (TaskId_t task_id : new_vm_info.active_tasks) {
            SLAType_t sla_type = RequiredSLA(task_id);

            //If any of the tasks on the machine are SLA0 or SLA1, 
            //we set has_sla01 to true which will cause the machine to be set to P0 
            //to give those tasks more performance.
            if (sla_type == SLA0 || sla_type == SLA1) has_sla01 = true; 

            // only_sla3 should only be true if all the tasks on the machine are SLA3
            if (sla_type != SLA3) only_sla3 = false;
        }
        // Set the machine to P3 if all tasks are SLA3 and there are no SLA0/1 tasks, 
        // otherwise set it to P0 to give better performance to the SLA0/1 tasks.
        CPUPerformance_t p = (!has_sla01 && only_sla3) ? P3 : P0;
        for (unsigned c = 0; c < new_machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, p);
    }
}

void Scheduler::PeriodicCheck(Time_t now) {
    // This method should be called from SchedulerCheck()
    // SchedulerCheck is called periodically by the simulator to allow you to monitor, make decisions, adjustments, etc.
    // Unlike the other invocations of the scheduler, this one doesn't report any specific event
    // Recommendation: Take advantage of this function to do some monitoring and adjustments as necessary
}

void Scheduler::Shutdown(Time_t time) {
    // Do your final reporting and bookkeeping here.
    // Report about the total energy consumed
    // Report about the SLA compliance
    // Shutdown everything to be tidy :-)
    // for(auto & vm: vms) {
    //     VM_Shutdown(vm);
    // }
    for (unsigned i = 0; i < total_machines; i++) {
        VMId_t vm = vm_for_machine[i];
        if (vm != NO_VM) VM_Shutdown(vm);
    }
    SimOutput("SimulationComplete(): Finished!", 4);
    SimOutput("SimulationComplete(): Time is " + to_string(time), 4);
}

void Scheduler::TaskComplete(Time_t now, TaskId_t task_id) {
    // Do any bookkeeping necessary for the data structures
    // Decide if a machine is to be turned off, slowed down, or VMs to be migrated according to your policy
    // This is an opportunity to make any adjustments to optimize performance/energy
    
    // Looking for the task that is being completed to find which machine it was on
    MachineId_t machine_id = 0;
    bool found = false;
    for (std::pair<const TaskId_t, MachineId_t> entry : task_to_machine) {
        if (entry.first == task_id) {
            // Found the task
            machine_id = entry.second;
            found = true;
            break;
        }
    }
    if (!found) return; // Couldn't find the task, just return
    task_to_machine.erase(task_id); // Remove the task from the mapping 

    VMId_t vm = vm_for_machine[machine_id];
    if (vm != NO_VM) {
        // Machine has a VM attached to it
        VMInfo_t vm_info = VM_GetInfo(vm);
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);

        // Look at the remaining tasks on the VM
        if (vm_info.active_tasks.empty()) {
            // Set the P state accordingly based on whether machine is in the pool or not
            CPUPerformance_t idle = pool_machine[machine_id] ? P0 : P3;
            for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, idle);
        } else {
            // Update the performance accordingly based on the SLAs of the remaining tasks on the VM.
            bool has_sla01 = false;
            bool only_sla3 = true;
            for (TaskId_t task_id : vm_info.active_tasks) {
                SLAType_t sla_type = RequiredSLA(task_id);

                //If any of the tasks on the machine are SLA0 or SLA1, 
                //we set has_sla01 to true which will cause the machine to be set to P0 
                //to give those tasks more performance.
                if (sla_type == SLA0 || sla_type == SLA1) has_sla01 = true;

                // only_sla3 should only be true if all the tasks on the machine are SLA3
                if (sla_type != SLA3) only_sla3 = false;
            }
            
            // Set the machine to P3 if all tasks are SLA3 and there are no SLA0/1 tasks, 
            // otherwise set it to P0 to give better performance to the SLA0/1 tasks.
            CPUPerformance_t p = (!has_sla01 && only_sla3) ? P3 : P0;
            for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, p);
        }
    }
    SimOutput("Scheduler::TaskComplete(): Task " + to_string(task_id) + " is complete at " + to_string(now), 4);
}

void Scheduler::OnMachineReady(Time_t time, MachineId_t machine_id) {
    // Since we are waking machines up on demand when we get new tasks that can't be placed, 
    // we know that if a machine is becoming ready, 
    // it must be because we tried to wake it up for a specific task.
    waking.erase(machine_id);

    // Look for corresponding machine and task in the pending wake list to find which task we are trying to place on this machine
    TaskId_t task_id = 0;
    bool found = false;
    for (std::pair<const MachineId_t, TaskId_t> entry : pending_wake_task) {
        if (entry.first == machine_id) {
            task_id = entry.second;
            found = true;
            break;
        }
    }
    if (!found) return;
    pending_wake_task.erase(machine_id); // Remove the task from the pending wake list since we are now handling it

    // Get the required info for VM needed to place the task so we can place task on the machine
    const SLAType_t sla_type = RequiredSLA(task_id);
    const VMType_t vm_type = RequiredVMType(task_id);
    CPUType_t cpu_type = Machine_GetCPUType(machine_id);
    VMId_t vm = VM_Create(vm_type, cpu_type);
    VM_Attach(vm, machine_id);
    vm_for_machine[machine_id] = vm;

    // Set the priority based on SLA, default to MID_PRIORITY
    Priority_t priority = MID_PRIORITY;
    if (sla_type == SLA0) priority = HIGH_PRIORITY;
    else if (sla_type == SLA1) priority = MID_PRIORITY;
    else if (sla_type == SLA2) priority = MID_PRIORITY;
    else if (sla_type == SLA3) priority = LOW_PRIORITY;

    // For SLA0/1/2 tasks, boost the machine to P0 before starting the work.
    if (sla_type != SLA3) {
        MachineInfo_t machine_info = Machine_GetInfo(machine_id);
        for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, P0);
    }

    // Add the task to the VM and update the mapping of which machine the task is on
    VM_AddTask(vm, task_id, priority);
    task_to_machine[task_id] = machine_id;

    // Set P-state accordingly based on SLA of task
    VMInfo_t vm_info = VM_GetInfo(vm);
    MachineInfo_t machine_info = Machine_GetInfo(machine_id);
    if (vm_info.active_tasks.empty()) {
        // VM has no tasks, set machine's P-state to appropriate idle P-state depending on whether it's in the pool or not
        CPUPerformance_t idle = pool_machine[machine_id] ? P0 : P3;
        for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, idle);
    } else {
        // Update the performance accordingly based on the SLAs of the remaining tasks on the VM.
        bool has_sla01 = false;
        bool only_sla3 = true;
        for (TaskId_t task_id : vm_info.active_tasks) {
            SLAType_t s = RequiredSLA(task_id);

            //If any of the tasks on the machine are SLA0 or SLA1, 
            //we set has_sla01 to true which will cause the machine to be set to P0 
            //to give those tasks more performance.
            if (s == SLA0 || s == SLA1) has_sla01 = true;

            // only_sla3 should only be true if all the tasks on the machine are SLA3
            if (s != SLA3) only_sla3 = false;
        }
        // Set the machine to P3 if all tasks are SLA3 and there are no SLA0/1 tasks, 
        // otherwise set it to P0 to give better performance to the SLA0/1 tasks.
        CPUPerformance_t p = (!has_sla01 && only_sla3) ? P3 : P0;
        for (unsigned c = 0; c < machine_info.num_cpus; c++) Machine_SetCorePerformance(machine_id, c, p);
    }
}


// Public interface below

static Scheduler Scheduler;

void InitScheduler() {
    SimOutput("InitScheduler(): Initializing scheduler", 4);
    Scheduler.Init();
}

void HandleNewTask(Time_t time, TaskId_t task_id) {
    SimOutput("HandleNewTask(): Received new task " + to_string(task_id) + " at time " + to_string(time), 4);
    Scheduler.NewTask(time, task_id);
}

void HandleTaskCompletion(Time_t time, TaskId_t task_id) {
    SimOutput("HandleTaskCompletion(): Task " + to_string(task_id) + " completed at time " + to_string(time), 4);
    Scheduler.TaskComplete(time, task_id);
}

void MemoryWarning(Time_t time, MachineId_t machine_id) {
    // The simulator is alerting you that machine identified by machine_id is overcommitted
    SimOutput("MemoryWarning(): Overflow at " + to_string(machine_id) + " was detected at time " + to_string(time), 0);
}

void MigrationDone(Time_t time, VMId_t vm_id) {
    // The function is called on to alert you that migration is complete
    SimOutput("MigrationDone(): Migration of VM " + to_string(vm_id) + " was completed at time " + to_string(time), 4);
    Scheduler.MigrationComplete(time, vm_id);
    // migrating = false;
}

void SchedulerCheck(Time_t time) {
    // This function is called periodically by the simulator, no specific event
    SimOutput("SchedulerCheck(): SchedulerCheck() called at " + to_string(time), 4);
    Scheduler.PeriodicCheck(time);
    // static unsigned counts = 0;
    // counts++;
    // if(counts == 10) {
    //     migrating = true;
    //     VM_Migrate(1, 9);
    // }
}

void SimulationComplete(Time_t time) {
    // This function is called before the simulation terminates Add whatever you feel like.
    cout << "SLA violation report" << endl;
    cout << "SLA0: " << GetSLAReport(SLA0) << "%" << endl;
    cout << "SLA1: " << GetSLAReport(SLA1) << "%" << endl;
    cout << "SLA2: " << GetSLAReport(SLA2) << "%" << endl;     // SLA3 do not have SLA violation issues
    cout << "Total Energy " << Machine_GetClusterEnergy() << "KW-Hour" << endl;
    cout << "Simulation run finished in " << double(time)/1000000 << " seconds" << endl;
    SimOutput("SimulationComplete(): Simulation finished at time " + to_string(time), 4);
    
    Scheduler.Shutdown(time);
}

void SLAWarning(Time_t time, TaskId_t task_id) {
    // There's an SLA warning! Prioritize this task
    SetTaskPriority(task_id, HIGH_PRIORITY);
    Scheduler.BoostMachineForSlaTask(task_id);

}


// Helper function to boost a machine to P0 when an SLA violation is detected for a task on that machine.
void Scheduler::BoostMachineForSlaTask(TaskId_t task_id) {
    MachineId_t machine_id = 0; // placeholder
    bool found = false;
    for (std::pair<const TaskId_t, MachineId_t> entry : task_to_machine) {
        // Look at every entry in the task and machine mappings
        if (entry.first == task_id) {
            // Found the task we are concerned about, now we can boost the machine to P0
            machine_id = entry.second;
            found = true;
            break;
        }
    }

    if (!found) { 
        // If we can't find the task, we can't boost the machine, so we just return
        return;
    }

    MachineInfo_t machine_info = Machine_GetInfo(machine_id);
    for (unsigned c = 0; c < machine_info.num_cpus; c++) {
        // Set all of the cores on this machine to highest performance state to try to help the task meet its SLA
        Machine_SetCorePerformance(machine_id, c, P0);
    }
}


void StateChangeComplete(Time_t time, MachineId_t machine_id) {
    // Called in response to an earlier request to change the state of a machine
    Scheduler.OnMachineReady(time, machine_id);
}